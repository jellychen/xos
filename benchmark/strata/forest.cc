/**
 * @file forest.cc
 * @brief A large versioned namespace checked with independent immutable byte images.
 */

#include "backend.h"
#include "workspace-fixture.h"

#include <components/strata/fs/dev-cxx.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <map>
#include <optional>
#include <random>
#include <set>
#include <string_view>
#include <thread>

namespace {

std::map<unsigned, unsigned>              renamed;
std::map<unsigned, std::vector<unsigned>> events;

using namespace XOS::Strata;
using Dev::Status;
using Dev::Workspace;
using Clock   = std::chrono::steady_clock;
using Id      = std::int64_t;
using Bytes   = std::vector<unsigned char>;
using Image   = std::vector<const Bytes*>;
using Changes = std::vector<std::pair<unsigned, const Bytes*>>;
using Path    = std::filesystem::path;

std::deque<Bytes>                   content;
std::vector<std::pair<Id, Changes>> archive;
std::array<Id, 11>                  counts{};
std::mt19937                        randomizer;
Id                                  conflicts = 0, forks = 0, merges = 0;
unsigned                            workers  = 1;
thread_local Id                     compared = 0, reads = 0, restores = 0;
thread_local unsigned               shard = 0;
unsigned                            files = 0, limit = 0, fresh = 0;
/*
 * Count completed views separately from point and delta checks. Full mode
 * reads every path twice, once through its snapshot and once after rollback.
 */
bool               changing = false, exhaustive = false;
thread_local Id    historical = 0, live = 0, historicalFiles = 0, liveFiles = 0;
thread_local Id    historicalBytes = 0, liveBytes = 0;
std::size_t        retained = 0, firstKept = 0;
unsigned           adjustments = 0, refused = 0, maintenance = 0;
constexpr unsigned kGroup = 1000;

/**
 * @brief Stop on any unexpected outcome, including a partial operation.
 * @param valid Expected result.
 * @param line Source line of the invariant.
 */
void Check(bool valid, int line) {
    if (!valid) {
        std::fprintf(
            stderr,
            "Forest mismatch line=%d after=%zu errno=%d reads=%lld\n",
            line,
            archive.size(),
            errno,
            static_cast<long long>(reads));
        std::abort();
    }
}

#define STRATA_CHECK(test) Check((test), __LINE__)
#define STRATA_OK(call) STRATA_CHECK((call) == Status::SUCCESS)

/**
 * @brief Spread temporary and original files across the same set of directories.
 * @param i Stable model key.
 * @return Absolute path with a unique basename.
 */
std::string Name(unsigned i) {
    return "/d" + std::to_string((i % files) / kGroup) + "/entry-" + std::to_string(i);
}

/**
 * @brief Generate original bytes independently of the engine.
 * @param size Requested length.
 * @return Bytes including a NUL so both-side edits need explicit resolution.
 */
Bytes Make(std::size_t size) {
    Bytes out(size);
    for (std::size_t i = 1; i < size; ++i) {
        out[i] = static_cast<unsigned char>(randomizer());
    }
    return out;
}

/**
 * @brief Compare optional contents and distinguish missing from empty.
 * @param a Original bytes or null for absence.
 * @param b New bytes or null for absence.
 * @return True for an unchanged file.
 */
bool Same(const Bytes* a, const Bytes* b) {
    return a == b || (a && b && *a == *b);
}

/**
 * @brief Verify both existing and missing files one by one.
 * @param work Open workspace.
 * @param version Zero for live state.
 * @param key Model index.
 * @param expected Expected file, or null after deletion.
 */
void Read(Workspace& work, Id version, unsigned key, const Bytes* expected) {
    const auto name = Name(key);
    ++reads;
    if (!expected) {
        Version info;
        STRATA_CHECK(
            (version ? work.At(version).Stat(name, info) : work.Stat(name, info)) ==
            Status::NOT_FOUND);
        return;
    }
    Bytes      actual;
    const auto status =
        version ? work.At(version).ReadFile(name, actual) : work.ReadFile(name, actual);
    if (status != Status::SUCCESS || actual != *expected) {
        std::fprintf(
            stderr,
            "file=%s id=%lld status=%d got=%zu expected=%zu\n",
            name.c_str(),
            static_cast<long long>(version),
            static_cast<int>(status),
            actual.size(),
            expected->size());
        STRATA_CHECK(false);
    }
    compared += static_cast<Id>(actual.size());
}

/**
 * @brief Check all files and all directory listings at a checkpoint.
 * @param work Open volume.
 * @param version Retained version or zero for the active workspace.
 * @param view Independent complete image.
 */
void Full(Workspace& work, Id version, const Image& view) {
    const auto                            previousReads = reads;
    const auto                            previousBytes = compared;
    const auto                            start         = Clock::now();
    std::vector<std::vector<std::string>> groups(files / kGroup);
    for (unsigned i = 0; i < view.size(); ++i) {
        if (view[i]) {
            Read(work, version, i, view[i]);
            groups[(i % files) / kGroup].push_back("entry-" + std::to_string(i));
        }
    }
    std::vector<std::string> names, directories;
    for (unsigned d = 0; d < groups.size(); ++d) {
        const auto dir = "d" + std::to_string(d);
        directories.push_back(dir);
        STRATA_OK(version ? work.At(version).List("/" + dir, names) : work.List("/" + dir, names));
        std::ranges::sort(groups[d]);
        STRATA_CHECK(groups[d] == names);
    }
    std::ranges::sort(directories);
    STRATA_OK(version ? work.At(version).List("/", names) : work.List("/", names));
    STRATA_CHECK(directories == names);
    auto& completed = version ? historical : live;
    ++completed;
    (version ? historicalFiles : liveFiles) += reads - previousReads;
    (version ? historicalBytes : liveBytes) += compared - previousBytes;
    if (completed <= 3 || completed % 16 == 0 || completed == limit - firstKept) {
        std::fprintf(
            stderr,
            "shard=%u view=%s count=%lld id=%lld files=%lld bytes=%lld ms=%.3f\n",
            shard,
            version ? "history" : "live",
            static_cast<long long>(completed),
            static_cast<long long>(version),
            static_cast<long long>(reads - previousReads),
            static_cast<long long>(compared - previousBytes),
            std::chrono::duration<double, std::milli>(Clock::now() - start).count());
    }
}

/**
 * @brief Save fresh bytes under an existing or reusable name inside one batch.
 * @param volume Volume transaction.
 * @param image Independent file state.
 * @param i Key of the affected path.
 * @param bytes New file data.
 */
void Replace(Volume& volume, Image& image, unsigned i, Bytes bytes) {
    STRATA_CHECK(i < image.size());
    const int fd = volume.Open(Name(i), O_CREAT | O_TRUNC | O_WRONLY);
    STRATA_CHECK(fd >= 0);
    STRATA_CHECK(volume.Write(fd, bytes.data(), bytes.size()) == static_cast<Id>(bytes.size()));
    STRATA_CHECK(volume.Close(fd) == 0);
    image[i] = &content.emplace_back(std::move(bytes));
}

/**
 * @brief Generate small file churn, boundary writes, replacement and deletion in one transaction.
 * @param work Open active branch.
 * @param state Reference image to mutate independently.
 * @param contested Optional common file touched by both branches.
 */
void Edit(Workspace& work, Image& state, unsigned contested) {
    STRATA_CHECK(work.Native().Batch([&](Volume& v) {
        if (contested < files) {
            Replace(v, state, contested, Make(83 + randomizer() % 123));
        }
        const auto n = 12 + randomizer() % 21;
        for (unsigned j = 0; j < n; ++j) {
            const unsigned i = randomizer() % files;
            if (i == contested) {
                continue;
            }
            const unsigned op = state[i] ? randomizer() % counts.size() : 0;
            ++counts[op];
            events[i].push_back(state[i] ? op : 11);
            const auto path = Name(i);
            if (op == 0) {
                Replace(v, state, i, Make(1 + randomizer() % 4096));
            } else if (op == 1) {
                Replace(v, state, fresh++, Make(1 + randomizer() % 4096));
            } else if (op == 2 || op == 3) {
                STRATA_CHECK(v.Unlink(path) == 0);
                state[i] = nullptr;
                if (op == 3) {
                    Replace(v, state, i, Make(1 + randomizer() % 4096));
                }
            } else if (op == 4 || op == 5) {
                const auto length = op == 4 ? 0 : randomizer() % 8192;
                STRATA_CHECK(v.Truncate(path, length) == 0);
                auto& modified = content.emplace_back(*state[i]);
                modified.resize(length);
                state[i] = &modified;
            } else if (op == 6) {
                STRATA_CHECK(fresh < state.size() && v.Rename(path, Name(fresh)) == 0);
                renamed[i]     = fresh;
                state[fresh++] = state[i];
                state[i]       = nullptr;
            } else {
                const int fd = v.Open(path, O_RDWR);
                STRATA_CHECK(fd >= 0);
                const auto position = op == 7   ? state[i]->size()
                                      : op == 8 ? 65530U
                                                : randomizer() % (state[i]->size() + 1);
                if (op == 10) {
                    Bytes      bytes(1024);
                    const auto copied = std::min(bytes.size(), state[i]->size() - position);
                    STRATA_CHECK(
                        v.Pread(fd, bytes.data(), bytes.size(), position) ==
                        static_cast<Id>(copied));
                    STRATA_CHECK(
                        std::equal(
                            bytes.begin(), bytes.begin() + copied, state[i]->begin() + position));
                    ++reads;
                    compared += copied;
                } else {
                    const auto part = Make(1 + randomizer() % 4096);
                    STRATA_CHECK(
                        v.Pwrite(fd, part.data(), part.size(), position) ==
                        static_cast<Id>(part.size()));
                    auto& modified = content.emplace_back(*state[i]);
                    modified.resize(std::max(modified.size(), position + part.size()));
                    std::copy(part.begin(), part.end(), modified.begin() + position);
                    state[i] = &modified;
                }
                STRATA_CHECK(v.Close(fd) == 0);
            }
        }
        return 0;
    }) == 0);
}

/**
 * @brief Independently derive and check the complete net change set of neighboring revisions.
 * @param work Open test volume.
 * @param from Earlier immutable revision.
 * @param to Later revision.
 * @param changes Exact additions, modifications and absences.
 */
void VerifyChanges(Workspace& work, Id from, Id to, const Changes& changes) {
    std::vector<std::string> paths, expected;
    for (const auto& [key, bytes] : changes) {
        expected.push_back(Name(key));
        Read(work, to, key, bytes);
    }
    std::ranges::sort(expected);
    STRATA_OK(work.DiffVersions(from, to, paths));
    STRATA_CHECK(paths == expected && !paths.empty());
}

/**
 * @brief Record only independent reference deltas, bounding memory for millions of file states.
 * @param work Active volume.
 * @param image Expected new state.
 * @param last Previously verified chronological state.
 * @param id New snapshot id.
 * @param operation Kind of commit.
 * @param start Wall clock before mutation and commit.
 */
void Record(
    Workspace&        work,
    const Image&      image,
    Image&            last,
    Id                id,
    const char*       operation,
    Clock::time_point start) {
    const auto duration = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
    Changes    diff;
    if (!archive.empty()) {
        STRATA_CHECK(id > archive.back().first);
        for (unsigned i = 0; i < fresh; ++i) {
            if (!Same(last[i], image[i])) {
                diff.emplace_back(i, image[i]);
                last[i] = image[i];
            }
        }
        VerifyChanges(work, archive.back().first, id, diff);
    } else {
        last = image;
    }
    archive.emplace_back(id, std::move(diff));
    if (archive.size() > retained) {
        firstKept = std::max(firstKept, archive.size() - retained);
    }
    std::printf(
        "%zu,%lld,%s,%zu,%.3f,%lld,%lld,%lld,%lld\n",
        archive.size(),
        static_cast<long long>(id),
        operation,
        archive.size() == 1 ? files : archive.back().second.size(),
        duration,
        static_cast<long long>(forks),
        static_cast<long long>(merges),
        static_cast<long long>(conflicts),
        static_cast<long long>(compared));
    if (archive.size() % 16 == 0 || archive.size() == 1) {
        std::fflush(stdout);
    }
}

/**
 * @brief Commit a random edit and check all modified paths.
 * @param work Active workspace.
 * @param image Reference state of this branch.
 * @param last Independent chronological state.
 * @param contested Optional index shared with another fork.
 */
void Commit(Workspace& work, Image& image, Image& last, unsigned contested) {
    const auto start = Clock::now();
    Edit(work, image, contested);
    Id id = 0;
    STRATA_OK(work.CreateVersion(id, "edit"));
    Record(work, image, last, id, "edit", start);
}

/**
 * @brief Merge two independent binary trees, choosing whole files on divergent edits.
 * @param work Open workspace.
 * @param a Destination name.
 * @param b Source name.
 * @param base Common ancestor bytes.
 * @param left Expected destination state.
 * @param right Expected source state.
 * @param last Chronological reference state.
 */
void Join(
    Workspace&         work,
    const std::string& a,
    const std::string& b,
    Image&             base,
    const Image&       left,
    const Image&       right,
    Image&             last) {
    BranchOptions options;
    /*
     * A name-only move transfers the very same reference bytes. Carry
     * a concurrent edit to its destination, keeping the old name absent.
     */
    std::set<unsigned> followed;
    for (const auto& [old, moved] : renamed) {
        const auto& trace = events.at(old);
        if (std::ranges::find(trace, 3) != trace.end() ||
            std::ranges::find(trace, 11) != trace.end()) {
            /*
             * An overwrite through replacement creates another identity at the old name.
             */
            continue;
        }
        for (const auto* side : {&left, &right}) {
            const auto& other = side == &left ? right : left;
            if (base[old] && (*side)[moved] == base[old] && !(*side)[old] && other[old] &&
                !other[moved] && !Same(base[old], other[old])) {
                base[moved] = other[old];
                base[old]   = nullptr;
                followed.insert(old);
                followed.insert(moved);
            }
        }
    }
    for (unsigned i = 0; i < fresh; ++i) {
        if (followed.contains(i)) {
            continue;
        }
        if (Same(left[i], right[i]) || Same(base[i], right[i])) {
            base[i] = left[i];
        } else if (Same(base[i], left[i])) {
            base[i] = right[i];
        } else {
            const bool incoming = randomizer() % 2;
            options.choices_.push_back(
                {Name(i), incoming ? Resolution::TAKE_SOURCE : Resolution::KEEP_DESTINATION, {}});
            base[i] = incoming ? right[i] : left[i];
        }
    }
    BranchResult result;
    const auto   start = Clock::now();
    if (!options.choices_.empty()) {
        const auto status = work.MergeBranch(a, b, result);
        if (status != Status::CONFLICT ||
            result.conflict_count_ != static_cast<Id>(options.choices_.size())) {
            std::fprintf(
                stderr,
                "Conflict mismatch status=%d expected=%zu actual=%lld\n",
                static_cast<int>(status),
                options.choices_.size(),
                static_cast<long long>(result.conflict_count_));
            for (const auto& decision : options.choices_) {
                std::fprintf(stderr, "expected %s", decision.path_.c_str());
                for (const auto& [key, trace] : events) {
                    if (Name(key) == decision.path_) {
                        for (auto action : trace) {
                            std::fprintf(stderr, " %u", action);
                        }
                    }
                }
                std::fputc('\n', stderr);
            }
            for (const auto& name : result.conflicts_) {
                std::fprintf(stderr, "reported %s", name.c_str());
                for (const auto& [key, trace] : events) {
                    if (Name(key) == name) {
                        for (auto action : trace) {
                            std::fprintf(stderr, " %u", action);
                        }
                    }
                }
                std::fputc('\n', stderr);
            }
            STRATA_CHECK(false);
        }
        conflicts += result.conflict_count_;
        options.expected_        = result.previous_;
        options.expected_source_ = result.source_;
    }
    const auto status = work.MergeBranch(a, b, result, options);
    if (status != Status::SUCCESS) {
        std::fprintf(
            stderr,
            "Merge failed %s <- %s status=%d\n",
            a.c_str(),
            b.c_str(),
            static_cast<int>(status));
        for (const auto& name : result.conflicts_) {
            std::fprintf(stderr, "unresolved %s\n", name.c_str());
        }
        STRATA_CHECK(false);
    }
    ++merges;
    Record(work, base, last, result.head_, "merge", start);
    STRATA_OK(work.PublishBranch(a, result));
    STRATA_OK(work.CheckoutBranch("main"));
    STRATA_OK(work.RemoveBranch(a));
    STRATA_OK(work.RemoveBranch(b));
}

/**
 * @brief Compare the full visible catalogue with the independent retention model.
 * @param work Open workspace.
 */
void Catalogue(Workspace& work) {
    std::vector<Snapshot> versions;
    STRATA_OK(work.GetVersions(versions));
    STRATA_CHECK(versions.size() + firstKept == archive.size());
    Id current = 0;
    STRATA_OK(work.GetRetention(current));
    STRATA_CHECK(current == static_cast<Id>(retained));
    for (std::size_t i = 0; i < versions.size(); ++i) {
        STRATA_CHECK(versions[i].version_ == archive[archive.size() - i - 1].first);
    }
    if (firstKept) {
        Version absent;
        STRATA_CHECK(
            work.At(archive[firstKept - 1].first).Stat(Name(0), absent) == Status::NOT_FOUND);
        STRATA_CHECK(work.Rollback(archive.front().first) == Status::NOT_FOUND);
    }
}

/**
 * @brief Alternate expansion and pruning with concurrent collection on a clean main.
 * @param work Active volume.
 * @param image Current verified namespace.
 */
void Adjust(Workspace& work, const Image& image) {
    constexpr std::array<std::size_t, 10> kLimits{16, 64, 12, 128, 32, 512, 1, 24, 96, 2048};
    std::thread                           background([&] {
        for (int i = 0; i < 4; ++i) {
            STRATA_OK(work.TriggerMaintenance());
            STRATA_OK(work.WaitForMaintenance());
            STRATA_OK(work.TriggerGc());
            STRATA_OK(work.WaitForGc());
        }
    });
    do {
        retained = kLimits[adjustments++ % kLimits.size()];
        STRATA_OK(work.SetRetention(static_cast<Id>(retained)));
        if (archive.size() > retained) {
            firstKept = std::max(firstKept, archive.size() - retained);
        }
        Catalogue(work);
        const auto head = archive.back().first;
        for (unsigned i = 0; i < 32; ++i) {
            const auto key = (i * 3571 + archive.size()) % files;
            Read(work, head, key, image[key]);
        }
    } while (retained == 1);
    background.join();
    maintenance += 8;
    Catalogue(work);
    std::fprintf(
        stderr,
        "retention at=%zu cap=%zu visible=%zu expired=%zu queued=%u\n",
        archive.size(),
        retained,
        archive.size() - firstKept,
        firstKept,
        maintenance);
}

/**
 * @brief Reopen, recheck the full initial image and every changed file, then restore all versions.
 * @param path Closed volume.
 * @param initial Independent initial set.
 * @param final Expected final state.
 */
void Recover(const Path& path, const Image& initial, const Image& final) {
    auto choices = randomizer;
    choices.discard(shard);
    WorkspaceFixture         session;
    std::optional<Workspace> instance;
    auto&                    opened = instance.emplace();
    STRATA_OK(session.Open(opened, path, TestOptions(), false));
    std::vector<Snapshot> versions;
    STRATA_OK(opened.GetVersions(versions));
    STRATA_CHECK(archive.size() == limit);
    Catalogue(opened);
    auto                  current = initial;
    std::vector<unsigned> order;
    for (unsigned i = 0; i < limit; ++i) {
        const auto& [id, changes] = archive[i];
        if (i < firstKept) {
            Version absent;
            STRATA_CHECK(opened.At(id).Stat(Name(0), absent) == Status::NOT_FOUND);
            for (const auto& [key, bytes] : changes) {
                current[key] = bytes;
            }
            continue;
        }
        if ((i - firstKept) % workers != shard) {
            for (const auto& [key, bytes] : changes) {
                current[key] = bytes;
            }
            continue;
        }
        order.push_back(i);
        STRATA_CHECK(id == versions[limit - 1 - i].version_);
        if (i > firstKept) {
            VerifyChanges(opened, archive[i - 1].first, id, changes);
        }
        for (const auto& [key, bytes] : changes) {
            current[key] = bytes;
        }
        for (unsigned j = 0; j < 32; ++j) {
            const auto key = choices() % files;
            Read(opened, id, key, current[key]);
        }
        if (exhaustive || i == firstKept || i == (limit + firstKept) / 2 || i + 1 == limit) {
            Full(opened, id, current);
        }
    }
    STRATA_CHECK(std::equal(current.begin(), current.end(), final.begin(), Same));
    std::shuffle(order.begin(), order.end(), choices);
    for (auto i : order) {
        const auto& [id, changes] = archive[i];
        STRATA_OK(instance->Rollback(id));
        ++restores;
        if (exhaustive) {
            /*
             * Derive the selected image from the original model and every
             * chronological delta. Never use data returned by the engine as
             * the reference for a later checkout, even after retention.
             */
            current = initial;
            for (std::size_t step = 1; step <= i; ++step) {
                for (const auto& [key, bytes] : archive[step].second) {
                    current[key] = bytes;
                }
            }
            if (restores % 31 == 0 || restores == static_cast<Id>(order.size())) {
                STRATA_OK(session.Close(*instance));
                STRATA_OK(session.Open(instance.emplace(), path, TestOptions(), false));
                Catalogue(*instance);
            }
            Full(*instance, 0, current);
        }
        for (const auto& [key, expected] : changes) {
            Read(*instance, 0, key, expected);
        }
        if (!i) {
            for (unsigned j = 0; j < 1000; ++j) {
                const auto key = choices() % files;
                Read(*instance, 0, key, initial[key]);
            }
        }
    }
    if (exhaustive) {
        STRATA_CHECK(historical == static_cast<Id>(order.size()) && live == historical);
        STRATA_CHECK(historicalBytes == liveBytes && historicalFiles == liveFiles);
        std::fprintf(
            stderr,
            "shard=%u complete history=%lld live=%lld files-per-pass=%lld bytes-per-pass=%lld\n",
            shard,
            static_cast<long long>(historical),
            static_cast<long long>(live),
            static_cast<long long>(historicalFiles),
            static_cast<long long>(historicalBytes));
    }
    STRATA_OK(instance->CheckoutBranch("main"));
    if (exhaustive) {
        Full(*instance, 0, final);
    }
    STRATA_OK(instance->VerifyStorage());
    STRATA_OK(session.Close(*instance));
}

/**
 * @brief Reproduce slow compaction on a disposable copy with no access to the source writer.
 * @param source Path of a captured test image.
 * @param path Fresh private destination.
 * @param budget Maximum number of maintenance slices.
 */
void MeasureCompact(const Path& source, const Path& path, unsigned budget) {
    STRATA_CHECK(std::filesystem::copy_file(source, path));
    WorkspaceFixture fixture;
    Workspace        work;
    auto             options = TestOptions();
    STRATA_OK(fixture.Open(work, path, options, false));
    bool more = true;
    std::puts("slices,elapsed_ms,more,bytes,holes,fragments,largest,pages,journal");
    const auto start = Clock::now();
    for (unsigned i = 0; i <= budget; ++i) {
        if (i) {
            STRATA_OK(work.Compact(more));
        }
        if (!more || i == budget || i % 2048 == 0) {
            Space usage;
            STRATA_OK(work.GetUsage(usage));
            std::printf(
                "%u,%.3f,%d,%lld,%lld,%lld,%lld,%lld,%lld\n",
                i,
                std::chrono::duration<double, std::milli>(Clock::now() - start).count(),
                more,
                static_cast<long long>(usage.content_end_),
                static_cast<long long>(usage.holes_),
                static_cast<long long>(usage.fragments_),
                static_cast<long long>(usage.largest_hole_),
                static_cast<long long>(usage.metadata_pages_),
                static_cast<long long>(usage.metadata_log_));
            std::fflush(stdout);
        }
        if (!more) {
            break;
        }
    }
    STRATA_OK(work.VerifyStorage());
    STRATA_OK(fixture.Close(work));
}

/**
 * @brief Build a large workspace and create divergent histories of random length and direction.
 * @param path Fresh volume.
 */
void Run(const Path& path) {
    Image initial(files + limit * 16), last;
    fresh    = files;
    retained = limit;
    WorkspaceFixture session;
    Workspace        work;
    STRATA_OK(session.Open(work, path, TestOptions(), true));
    STRATA_OK(work.SetRetention(limit));
    const auto start = Clock::now();
    for (unsigned first = 0; first < files; first += kGroup) {
        STRATA_CHECK(work.Native().Batch([&](Volume& volume) {
            STRATA_CHECK(volume.Mkdir("/d" + std::to_string(first / kGroup)) == 0);
            for (unsigned i = first; i < first + kGroup; ++i) {
                Replace(volume, initial, i, Make(32 + randomizer() % 481));
            }
            return 0;
        }) == 0);
    }
    Id id = 0;
    STRATA_OK(work.CreateVersion(id, "initial"));
    Record(work, initial, last, id, "initial", start);
    Image main = initial;
    while (archive.size() < limit) {
        const auto remaining = limit - archive.size();
        if (remaining < 3 || randomizer() % 5 == 0) {
            Commit(work, main, last, files);
            continue;
        }
        const auto     suffix = std::to_string(archive.size());
        auto           a = "work/" + suffix, b = "peer/" + suffix;
        const unsigned shared = randomizer() % 3 ? randomizer() % files : files;
        renamed.clear();
        events.clear();
        STRATA_OK(work.ForkBranch(a));
        STRATA_OK(work.ForkBranch(b));
        forks += 2;
        auto           left = main, right = main;
        const unsigned first  = 1 + randomizer() % std::min<std::size_t>(remaining - 2, 4);
        const unsigned second = 1 + randomizer() % std::min<std::size_t>(remaining - first - 1, 4);
        STRATA_OK(work.CheckoutBranch(a));
        for (unsigned j = 0; j < first; ++j) {
            Commit(work, left, last, shared);
        }
        STRATA_OK(work.CheckoutBranch(b));
        for (unsigned j = 0; j < second; ++j) {
            Commit(work, right, last, shared);
        }
        if (changing && merges % 5 == 0) {
            STRATA_CHECK(work.SetRetention(1) == Status::BUSY);
            ++refused;
            Catalogue(work);
        }
        if (randomizer() % 2) {
            std::swap(a, b);
            left.swap(right);
        }
        Join(work, a, b, main, left, right, last);
        if (changing && merges % 4 == 0) {
            Adjust(work, main);
        }
        if (merges % 17 == 0) {
            STRATA_OK(work.TriggerGc());
            STRATA_OK(work.WaitForGc());
        }
    }
    STRATA_OK(work.Flush());
    STRATA_OK(work.Compact());
    STRATA_OK(session.Close(work));
    if (workers == 1) {
        Recover(path, initial, main);
    } else {
        /*
         * All private copies originate from exactly the same closed volume.
         * Share only the immutable independent model. Each worker covers one
         * residue of the retained sequence and one shuffled rollback order.
         */
        STRATA_CHECK(workers <= limit - firstKept);
        std::vector<std::thread>       threads;
        std::vector<std::array<Id, 3>> totals(workers);
        for (unsigned part = 0; part < workers; ++part) {
            threads.emplace_back([&, part] {
                shard                = part;
                const auto      copy = path.parent_path() / ("copy-" + std::to_string(part));
                std::error_code error;
                STRATA_CHECK(std::filesystem::copy_file(path, copy, error) && !error);
                Recover(copy, initial, main);
                STRATA_CHECK(std::filesystem::remove(copy, error) && !error);
                totals[part] = {compared, reads, restores};
            });
        }
        for (auto& thread : threads) {
            thread.join();
        }
        for (const auto& [bytes, checked, rolled] : totals) {
            compared += bytes;
            reads += checked;
            restores += rolled;
        }
    }
    STRATA_CHECK(restores == static_cast<Id>(limit - firstKept));
    std::fprintf(
        stderr,
        "adjustments=%u refused=%u maintenance=%u expired=%zu retained=%zu\n",
        adjustments,
        refused,
        maintenance,
        firstKept,
        archive.size() - firstKept);
    std::fprintf(
        stderr,
        "passed files=%u versions=%u reads=%lld bytes=%lld forks=%lld merges=%lld conflicts=%lld "
        "rollbacks=%lld volume=%llu ops",
        files,
        limit,
        static_cast<long long>(reads),
        static_cast<long long>(compared),
        static_cast<long long>(forks),
        static_cast<long long>(merges),
        static_cast<long long>(conflicts),
        static_cast<long long>(restores),
        static_cast<unsigned long long>(std::filesystem::file_size(path)));
    for (auto value : counts) {
        std::fprintf(stderr, " %lld", static_cast<long long>(value));
    }
    std::fputc('\n', stderr);
}

}

/**
 * @brief Run the requested workload using only generated files.
 * @param argc Argument count.
 * @param argv Initial file count, snapshot count, seed, optional retention or full mode and
 * full-mode worker count.
 * @return Zero after all cross-checks.
 */
int main(int argc, char** argv) {
    const auto root = std::filesystem::temp_directory_path() /
                      ("strata-forest-" + std::to_string(std::random_device{}()));
    STRATA_CHECK(std::filesystem::create_directory(root));
    STRATA_CHECK(argc >= 4 && argc <= 6);
    if (argc == 4 && std::string_view(argv[1]) == "compact-copy") {
        MeasureCompact(argv[2], root / "copy", std::strtoul(argv[3], nullptr, 10));
        STRATA_CHECK(std::filesystem::remove_all(root) > 0);
        return 0;
    }
    const std::string_view mode = argc >= 5 ? argv[4] : "";
    changing                    = mode == "retention" || mode == "retention-full";
    exhaustive                  = mode == "full" || mode == "retention-full";
    STRATA_CHECK(argc == 4 || changing || exhaustive);
    if (argc == 6) {
        workers = std::strtoul(argv[5], nullptr, 10);
        STRATA_CHECK(exhaustive && workers >= 1 && workers <= 8);
    }
    files = std::strtoul(argv[1], nullptr, 10);
    limit = std::strtoul(argv[2], nullptr, 10);
    STRATA_CHECK(files >= kGroup && files <= 1000000 && !(files % kGroup));
    STRATA_CHECK(limit >= 4 && limit <= 2048);
    randomizer.seed(static_cast<unsigned>(std::strtoul(argv[3], nullptr, 10)));
    std::puts("revision,id,operation,changed,commit_ms,forks,merges,conflicts,verified_bytes");
    Run(root / "volume");
    STRATA_CHECK(std::filesystem::remove_all(root) > 0);
    return 0;
}
