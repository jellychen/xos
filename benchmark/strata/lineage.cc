/**
 * @file lineage.cc
 * @brief Exercise repeated and criss-cross merges through retained and expired histories.
 */

#include "backend.h"
#include "workspace-fixture.h"

#include <components/strata/fs/dev.doctor.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <optional>
#include <random>

#ifdef STRATA_TEST_FORK
#include <csignal>
#include <poll.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace {

using namespace XOS::Strata;
using Dev::Status;
using Dev::Workspace;
using Id    = std::int64_t;
using Path  = std::filesystem::path;
using Image = std::map<std::string, std::string>;

/**
 * @brief Fail the whole run on setup, storage or reference errors.
 * @param valid Required test invariant.
 * @param line Call site in this fixture.
 */
void Check(bool valid, int line) {
    if (!valid) {
        std::fprintf(stderr, "Lineage failure at line %d, errno %d\n", line, errno);
        std::abort();
    }
}

#define LINEAGE_CHECK(expression) Check((expression), __LINE__)
#define LINEAGE_OK(expression) LINEAGE_CHECK((expression) == Status::SUCCESS)

/**
 * @brief Cumulative totals of successfully matched views, files and bytes.
 */
struct Verified {
    /**
     * @brief Successfully compared live and historical directory listings.
     */
    std::uint64_t views_ = 0;

    /**
     * @brief Files read across those views, including empty files.
     */
    std::uint64_t files_ = 0;

    /**
     * @brief Content bytes compared across all reads, including repeats.
     */
    std::uint64_t bytes_ = 0;
};

/**
 * @brief Running counters for this single-threaded test process.
 */
Verified verified;

/**
 * @brief Compare a flat folder listing and every byte without changing the current selector.
 * @param work Open public workspace.
 * @param id Retained version or zero for the active view.
 * @param image Expected absolute names and content.
 */
void Verify(Workspace& work, Id id, const Image& image) {
    std::vector<std::string> entries;
    LINEAGE_OK(id ? work.At(id).List("/", entries) : work.List("/", entries));
    LINEAGE_CHECK(entries.size() == image.size());
    std::size_t i = 0;
    for (const auto& [name, bytes] : image) {
        LINEAGE_CHECK(entries[i++] == name.substr(1));
        std::vector<unsigned char> actual;
        LINEAGE_OK(id ? work.At(id).ReadFile(name, actual) : work.ReadFile(name, actual));
        LINEAGE_CHECK(actual.size() == bytes.size());
        LINEAGE_CHECK(bytes.empty() || std::memcmp(actual.data(), bytes.data(), bytes.size()) == 0);
        ++verified.files_;
        verified.bytes_ += actual.size();
    }
    ++verified.views_;
}

/**
 * @brief Require both offline check and recovery to accept a clean, fully closed volume.
 * @param path Test-only physical volume.
 * @param count Number of visible snapshots, excluding expired graph nodes.
 * @return True if both passes agree with the public version list.
 */
bool Inspect(const Path& path, std::size_t count) {
    bool clean = true;
    for (const auto mode : {Dev::DoctorMode::CHECK, Dev::DoctorMode::RECOVER}) {
        Dev::Doctor       job;
        Dev::DoctorReport report;
        LINEAGE_OK(
            std::getenv("STRATA_TEST_WORKSPACES") ? job.StartVolume(path, nullptr, nullptr, mode)
                                                  : job.Start(path, nullptr, nullptr, mode));
        const auto status = job.Wait(&report);
        if (status != Status::SUCCESS || report.snapshots_ != count || report.repaired_roots_) {
            std::fprintf(
                stderr,
                "doctor mode=%d status=%d phase=%d visible=%llu expected=%zu\n",
                static_cast<int>(mode),
                static_cast<int>(status),
                static_cast<int>(report.phase_),
                static_cast<unsigned long long>(report.snapshots_),
                count);
            clean = false;
        }
    }
    return clean;
}

/**
 * @brief Bound the independent tree model by the same public retention rules.
 * @param history Expected immutable images, sorted from oldest to newest.
 * @param limit Requested maximum count.
 * @param pins Protected heads and the common ancestor for this round.
 */
void Limit(std::map<Id, Image>& history, std::size_t limit, std::initializer_list<Id> pins) {
    for (auto item = history.begin(); history.size() > limit;) {
        LINEAGE_CHECK(item != history.end());
        if (std::find(pins.begin(), pins.end(), item->first) == pins.end()) {
            item = history.erase(item);
        } else {
            ++item;
        }
    }
}

/**
 * @brief Verify the full visible catalog and all surviving trees through the public API.
 * @param work Workspace with an optional detached or branch checkout.
 * @param history Independent retained state, keyed by observed version ids.
 */
void CheckHistory(Workspace& work, const std::map<Id, Image>& history) {
    std::vector<Snapshot> versions;
    LINEAGE_OK(work.GetVersions(versions));
    LINEAGE_CHECK(versions.size() == history.size());
    auto expected = history.rbegin();
    for (const auto& marker : versions) {
        LINEAGE_CHECK(marker.version_ == expected->first);
        Verify(work, marker.version_, expected->second);
        ++expected;
    }
}

#ifdef STRATA_TEST_FORK

/**
 * @brief Interrupt a retention reduction, criss-cross merge, group barrier or reclamation.
 * @param original Closed template with both original branch names removed.
 * @param count Number of fresh child processes to interrupt.
 * @param originalLimit Persisted limit before the first retention change.
 * @param history Full independent catalog before lowering the retention limit.
 * @param deep Preferred merge base, no longer a branch head.
 * @param other Unmodified incoming branch head.
 * @param merged Expected content after merging the opposing histories.
 */
void Interrupt(
    const Path&                original,
    int                        count,
    Id                         originalLimit,
    const std::map<Id, Image>& history,
    Id                         deep,
    Id                         other,
    const Image&               merged) {
    const auto   root     = history.begin()->first;
    const auto   reverted = history.rbegin()->first;
    const auto   options  = TestOptions();
    const auto   path     = original.parent_path() / "interrupted";
    std::mt19937 random(121623);
    std::puts(
        "trial,stage,delay_us,retention,merged,head,checked_views,checked_files,checked_bytes");
    for (int trial = 0; trial < count; ++trial) {
        const int  stage = trial % 6;
        const auto delay = static_cast<unsigned>(random() % (trial % 4 < 2 ? 400 : 4000));
        LINEAGE_CHECK(std::filesystem::copy_file(original, path));
        int ready[2];
        LINEAGE_CHECK(pipe(ready) == 0);
        const auto pid = fork();
        LINEAGE_CHECK(pid >= 0);
        if (!pid) {
            close(ready[0]);
            const auto signal = [&](int at) {
                if (at == stage) {
                    LINEAGE_CHECK(write(ready[1], "x", 1) == 1);
                }
            };
            WorkspaceFixture child;
            Workspace        work;
            LINEAGE_OK(child.Open(work, path, options, false));
            LINEAGE_CHECK(work.SetRetention(3) == Status::BUSY);
            signal(0);
            LINEAGE_OK(work.SetRetention(4));
            signal(1);
            LINEAGE_OK(work.Flush());
            signal(2);
            BranchResult result;
            LINEAGE_OK(work.MergeBranch("ab", "ba", result));
            LINEAGE_CHECK(result.base_ == deep);
            signal(3);
            LINEAGE_OK(work.Flush());
            signal(4);
            LINEAGE_OK(work.TriggerGc());
            LINEAGE_OK(work.WaitForGc());
            signal(5);
            LINEAGE_OK(work.Compact());
            sleep(45);
            _exit(7);
        }
        close(ready[1]);
        pollfd     event{ready[0], POLLIN, 0};
        char       marker    = 0;
        const bool signalled = poll(&event, 1, 30000) == 1 && read(ready[0], &marker, 1) == 1;
        close(ready[0]);
        if (delay) {
            usleep(delay);
        }
        const auto killed = kill(pid, SIGKILL);
        int        status = 0;
        LINEAGE_CHECK(waitpid(pid, &status, 0) == pid);
        LINEAGE_CHECK(
            signalled && marker == 'x' && !killed && WIFSIGNALED(status) &&
            WTERMSIG(status) == SIGKILL);

        /*
         * Each successful barrier is a lower bound on what must be present.
         * The two opens must agree even if the first one replayed a log.
         */
        Id          retained = 0, head = 0;
        std::size_t visible = 0;
        for (int reopen = 0; reopen < 2; ++reopen) {
            WorkspaceFixture session;
            Workspace        work;
            LINEAGE_OK(session.Open(work, path, options, false));
            Id     limit = 0;
            Branch selected, source, main, absent;
            LINEAGE_OK(work.GetRetention(limit));
            LINEAGE_OK(work.GetBranch("main", main));
            LINEAGE_OK(work.GetBranch("ab", selected));
            LINEAGE_OK(work.GetBranch("ba", source));
            LINEAGE_CHECK(work.GetBranch("a", absent) == Status::NOT_FOUND);
            LINEAGE_CHECK(work.GetBranch("b", absent) == Status::NOT_FOUND);
            LINEAGE_CHECK(main.head_ == root && selected.active_ && source.head_ == other);
            LINEAGE_CHECK(!reopen || (retained == limit && head == selected.head_));
            head     = selected.head_;
            retained = limit;
            LINEAGE_CHECK(head >= reverted && (stage < 4 || head > reverted));
            LINEAGE_CHECK(limit == 4 || (limit == originalLimit && stage < 2 && head == reverted));
            auto expected = history;
            if (limit == 4) {
                Limit(expected, 4, {root, deep, reverted, other});
            }
            if (head != reverted) {
                expected[head] = merged;
                Limit(expected, 4, {root, head, other});
            }
            visible = expected.size();
            Verify(work, 0, expected.at(head));
            CheckHistory(work, expected);
            LINEAGE_OK(work.VerifyStorage());
            LINEAGE_OK(session.Close(work));
        }
        LINEAGE_CHECK(Inspect(path, visible));
        LINEAGE_CHECK(std::filesystem::remove(path));
        std::printf(
            "%d,%d,%u,%lld,%d,%lld,%llu,%llu,%llu\n",
            trial,
            stage,
            delay,
            static_cast<long long>(retained),
            head > reverted,
            static_cast<long long>(head),
            static_cast<unsigned long long>(verified.views_),
            static_cast<unsigned long long>(verified.files_),
            static_cast<unsigned long long>(verified.bytes_));
        std::fflush(stdout);
    }
}

#endif

/**
 * @brief Recreate two opposing merges and prove which maximal common ancestor won.
 * @param path Private host file.
 * @param depth Number of successive first-parent commits on the longer side.
 * @param early Create that deeper side first when true.
 * @param reverse Merge the unchanged joint tree into the reverted one when false.
 * @param trim Keep all versions, only the five branch heads, or three heads and their base.
 * @param interruptions Optional child count for the POSIX recovery test.
 * @return True for correct ancestry, result bytes and offline inspection.
 */
bool Cross(
    const Path&          path,
    int                  depth,
    bool                 early,
    bool                 reverse,
    int                  trim,
    [[maybe_unused]] int interruptions = 0) {
    const auto       options = TestOptions();
    WorkspaceFixture session;
    Workspace        work;
    LINEAGE_OK(session.Open(work, path, options, true));
    const Id originalLimit = depth + 16;
    LINEAGE_OK(work.SetRetention(originalLimit));
    Id root = 0, left = 0, right = 0, reverted = 0;
    LINEAGE_OK(work.WriteFile("/tag", "v0"));
    LINEAGE_OK(work.CreateVersion(root));
    LINEAGE_OK(work.ForkBranch("a"));
    LINEAGE_OK(work.ForkBranch("b"));
    std::map<Id, Image> history{
        {root, {{"/tag", "v0"}}}
    };
    Image      deep   = history.at(root);
    const auto longer = [&] {
        LINEAGE_OK(work.CheckoutBranch("a"));
        for (int i = 1; i <= depth; ++i) {
            const auto value = std::to_string(i);
            LINEAGE_OK(work.WriteFile("/unit", value));
            LINEAGE_OK(work.CreateVersion(left));
            deep["/unit"] = value;
            history[left] = deep;
        }
    };
    const auto shorter = [&] {
        LINEAGE_OK(work.CheckoutBranch("b"));
        LINEAGE_OK(work.WriteFile("/tag", "v1"));
        LINEAGE_OK(work.CreateVersion(right));
        history[right] = {
            {"/tag", "v1"}
        };
    };
    if (early) {
        longer();
        shorter();
    } else {
        shorter();
        longer();
    }

    /*
     * The two merge commits contain identical bytes but distinct ordered parents.
     * Reverting just /tag makes a wrong common ancestor observable in the output.
     */
    Image combined   = deep;
    combined["/tag"] = "v1";
    BranchResult ab, ba;
    LINEAGE_OK(work.MergeBranch("a", "b", ab, {.into_ = "ab"}));
    LINEAGE_OK(work.MergeBranch("b", "a", ba, {.into_ = "ba"}));
    LINEAGE_CHECK(ab.base_ == root && ba.base_ == root && ab.head_ != ba.head_);
    history[ab.head_] = history[ba.head_] = combined;
    LINEAGE_OK(work.CheckoutBranch("ab"));
    LINEAGE_OK(work.WriteFile("/tag", "v0"));
    LINEAGE_OK(work.CreateVersion(reverted));
    history[reverted] = deep;
    /*
     * Depth one is a tie. The engines use different id spaces so a
     * tie can select different content despite the same ordering rule.
     */
    const auto  expected   = depth == 1 ? std::min(left, right) : left;
    const auto  hiddenId   = expected == left ? right : left;
    const auto& finalImage = expected == left ? combined : deep;
    const auto  limit      = trim == 2 ? 4 : 5;
    if (trim) {
        if (trim == 2) {
            /*
             * Neither original head is a named branch now. The better base
             * must stay readable even when the shallower commit is newer.
             */
            LINEAGE_OK(work.RemoveBranch("a", left));
            LINEAGE_OK(work.RemoveBranch("b", right));
#ifdef STRATA_TEST_FORK
            if (interruptions) {
                LINEAGE_OK(work.Flush());
                LINEAGE_OK(session.Close(work));
                Interrupt(
                    path, interruptions, originalLimit, history, expected, ba.head_, combined);
                return true;
            }
#endif
            Limit(history, limit, {root, expected, reverted, ba.head_});
        } else {
            Limit(history, limit, {root, left, right, reverted, ba.head_});
        }
        LINEAGE_OK(work.SetRetention(limit));
        LINEAGE_CHECK(work.SetRetention(limit - 1) == Status::BUSY);
        LINEAGE_CHECK(work.SetRetention(2) == Status::BUSY);
        Id retained = 0;
        LINEAGE_OK(work.GetRetention(retained));
        LINEAGE_CHECK(retained == limit);
        CheckHistory(work, history);
        LINEAGE_OK(work.TriggerGc());
        LINEAGE_OK(work.WaitForGc());
        LINEAGE_OK(work.Compact());
    }
    LINEAGE_OK(work.Flush());
    LINEAGE_OK(session.Close(work));

    Workspace next;
    LINEAGE_OK(session.Open(next, path, options, false));
    CheckHistory(next, history);
    if (trim == 2) {
        std::vector<unsigned char> hidden;
        LINEAGE_CHECK(next.At(hiddenId).ReadFile("/tag", hidden) == Status::NOT_FOUND);
    }
    LINEAGE_OK(next.Rollback(root));
    Verify(next, 0, history.at(root));
    const auto* target = reverse ? "ba" : "ab";
    const auto* source = reverse ? "ab" : "ba";
    LINEAGE_OK(next.CheckoutBranch(target));
    BranchResult result;
    LINEAGE_OK(next.MergeBranch(target, source, result));
    std::vector<unsigned char> tag;
    LINEAGE_OK(next.At(result.head_).ReadFile("/tag", tag));
    const std::string actual(tag.begin(), tag.end());
    const bool        correct = result.base_ == expected && actual == finalImage.at("/tag");
    if (correct) {
        Verify(next, result.head_, finalImage);
        Verify(next, 0, finalImage);
    }
    BranchResult repeat;
    LINEAGE_OK(next.MergeBranch(target, source, repeat));
    LINEAGE_CHECK(
        repeat.unchanged_ && repeat.head_ == result.head_ && repeat.base_ == result.source_);
    if (correct) {
        history[result.head_] = finalImage;
        if (trim == 2) {
            Limit(history, limit, {root, result.source_, result.head_});
        } else if (trim) {
            Limit(history, limit, {root, left, right, result.source_, result.head_});
        }
        CheckHistory(next, history);
    }
    LINEAGE_OK(next.VerifyStorage());
    LINEAGE_OK(session.Close(next));
    const auto clean = Inspect(path, history.size());
    std::printf(
        "%d,%d,%d,%d,%lld,%lld,%lld,%s,%d,%s\n",
        depth,
        early,
        reverse,
        trim,
        static_cast<long long>(left),
        static_cast<long long>(right),
        static_cast<long long>(result.base_),
        actual.c_str(),
        clean,
        correct && clean ? "pass" : "fail");
    std::fflush(stdout);
    return correct && clean;
}

/**
 * @brief Distinguish refused retention changes from an actual aborted commit.
 * @param path Disposable workspace or shared volume.
 */
void Refused(const Path& path) {
    WorkspaceFixture session;
    Workspace        work;
    const auto       options = TestOptions();
    LINEAGE_OK(session.Open(work, path, options, true));
    Id first = 0, retry = 0;
    LINEAGE_OK(work.WriteFile("/item", "one"));
    LINEAGE_OK(work.CreateVersion(first));
    LINEAGE_OK(work.ForkBranch("alias"));
    LINEAGE_OK(work.SetRetention(1));
    LINEAGE_OK(work.CheckoutBranch("alias"));
    LINEAGE_OK(work.WriteFile("/item", "two"));

    /*
     * The attempted commit would separate the heads. The new file remains
     * dirty and the old snapshot stays visible, even across repeated retries.
     */
    for (int i = 0; i < 8; ++i) {
        LINEAGE_CHECK(work.CreateVersion(retry) == Status::BUSY);
        LINEAGE_CHECK(retry == 0);
        Verify(
            work,
            0,
            {
                {"/item", "two"}
        });
        CheckHistory(
            work,
            {
                {first, {{"/item", "one"}}}
        });
    }
    LINEAGE_OK(work.SetRetention(2));
    LINEAGE_OK(work.CreateVersion(retry));
    LINEAGE_CHECK(retry > first);
    LINEAGE_CHECK(work.SetRetention(1) == Status::BUSY);
    LINEAGE_OK(work.Flush());
    LINEAGE_OK(session.Close(work));
    LINEAGE_CHECK(Inspect(path, 2));

    Workspace recovered;
    LINEAGE_OK(session.Open(recovered, path, options, false));
    Id retained = 0;
    LINEAGE_OK(recovered.GetRetention(retained));
    LINEAGE_CHECK(retained == 2);
    CheckHistory(
        recovered,
        {
            {first, {{"/item", "one"}}},
            {retry, {{"/item", "two"}}}
    });
    BranchResult result;
    LINEAGE_OK(recovered.MergeBranch("alias", "main", result));
    LINEAGE_CHECK(result.unchanged_ && result.base_ == first && result.head_ == retry);
    LINEAGE_OK(session.Close(recovered));
}

/**
 * @brief Change both sides every round and re-merge through holes in the version catalog.
 * @param path Disposable workspace or shared volume.
 * @param rounds Number of opposing edits and repeated merges.
 */
void Cycles(const Path& path, int rounds) {
    using Clock                      = std::chrono::steady_clock;
    const auto               options = TestOptions();
    WorkspaceFixture         session;
    std::optional<Workspace> current;
    LINEAGE_OK(session.Open(current.emplace(), path, options, true));
    Id root = 0, left = 0, right = 0;
    LINEAGE_OK(current->WriteFile("/anchor", "fixed"));
    LINEAGE_OK(current->CreateVersion(root));
    LINEAGE_OK(current->ForkBranch("left"));
    LINEAGE_OK(current->ForkBranch("right"));
    left = right = root;
    Image local{
        {"/anchor", "fixed"}
    },
        remote = local;
    std::map<Id, Image> history{
        {root, local}
    };
    std::size_t limit = 0;

    /*
     * A fixed seed determines binary payloads. An empty regular file remains
     * distinct from deletion. Reuse of /data after removal creates a fresh id.
     */
    std::mt19937 random(711925);
    std::puts(
        "round,retention,visible,base,source,merged,checked_views,checked_files,checked_bytes,"
        "merge_us,ancestor_us,reopened");
    for (int i = 1; i <= rounds; ++i) {
        auto& work = *current;
        if ((i - 1) % 17 == 0) {
            limit = 4 + random() % 13;
            LINEAGE_OK(work.SetRetention(static_cast<Id>(limit)));
            Limit(history, limit, {root, left, right});
            if (left != root) {
                LINEAGE_CHECK(work.SetRetention(1) == Status::BUSY);
            }
            CheckHistory(work, history);
        }
        const auto previous = right;
        LINEAGE_OK(work.CheckoutBranch("left"));
        local["/local"] = "left-" + std::to_string(i);
        LINEAGE_OK(work.WriteFile("/local", local.at("/local")));
        LINEAGE_OK(work.CreateVersion(left));
        history[left] = local;
        Limit(history, limit, {root, left, right});

        LINEAGE_OK(work.CheckoutBranch("right"));
        remote["/counter"] = std::to_string(i);
        LINEAGE_OK(work.WriteFile("/counter", remote.at("/counter")));
        if (i % 5 == 0) {
            LINEAGE_OK(work.RemoveFile("/data"));
            remote.erase("/data");
        } else {
            auto& bytes = remote["/data"];
            bytes.resize(i % 5 == 2 ? 0 : (i % 7 == 0 ? 65537 : 4095 + i % 3));
            for (auto& byte : bytes) {
                byte = static_cast<char>(random());
            }
            LINEAGE_OK(work.WriteFile("/data", bytes));
        }
        LINEAGE_OK(work.CreateVersion(right));
        history[right] = remote;
        Limit(history, limit, {root, left, right, previous});
        CheckHistory(work, history);

        /*
         * Detached rollbacks must neither advance the branches nor erase a
         * merge parent. The current view stays put for an inactive destination.
         */
        const bool detached = i % 9 == 0;
        if (detached) {
            LINEAGE_OK(work.Rollback(root));
        }
        BranchResult merged;
        const auto   start = Clock::now();
        LINEAGE_OK(work.MergeBranch("left", "right", merged));
        const auto end = Clock::now();
        LINEAGE_CHECK(
            merged.base_ == previous && merged.previous_ == left && merged.source_ == right &&
            merged.head_ > right);
        Verify(work, 0, detached ? history.at(root) : remote);
        left            = merged.head_;
        local           = remote;
        local["/local"] = "left-" + std::to_string(i);
        history[left]   = local;
        Limit(history, limit, {root, left, right});
        CheckHistory(work, history);

        /*
         * A distant, already integrated ancestor exercises graph lookup only.
         * Include the full public call in this separate timing.
         */
        BranchResult repeat;
        const auto   check = Clock::now();
        LINEAGE_OK(work.MergeBranch("left", "main", repeat));
        const auto checked = Clock::now();
        LINEAGE_CHECK(repeat.base_ == root && repeat.unchanged_ && repeat.head_ == left);
        LINEAGE_OK(work.MergeBranch("left", "right", repeat));
        LINEAGE_CHECK(repeat.base_ == right && repeat.unchanged_ && repeat.head_ == left);
        LINEAGE_OK(work.CheckoutBranch("left"));
        Verify(work, 0, local);

        if (i % 11 == 0) {
            LINEAGE_OK(work.TriggerGc());
            LINEAGE_OK(work.WaitForGc());
        }
        const bool reopen = i % 64 == 0 || i == rounds;
        if (reopen) {
            LINEAGE_OK(work.Flush());
            LINEAGE_OK(work.Compact());
            LINEAGE_OK(session.Close(work));
            LINEAGE_CHECK(Inspect(path, history.size()));
            LINEAGE_OK(session.Open(current.emplace(), path, options, false));
            CheckHistory(*current, history);
            Verify(*current, 0, local);
            LINEAGE_OK(current->VerifyStorage());
        }
        using Micros = std::chrono::duration<double, std::micro>;
        std::printf(
            "%d,%zu,%zu,%lld,%lld,%lld,%llu,%llu,%llu,%.3f,%.3f,%d\n",
            i,
            limit,
            history.size(),
            static_cast<long long>(previous),
            static_cast<long long>(right),
            static_cast<long long>(left),
            static_cast<unsigned long long>(verified.views_),
            static_cast<unsigned long long>(verified.files_),
            static_cast<unsigned long long>(verified.bytes_),
            Micros(end - start).count(),
            Micros(checked - check).count(),
            reopen);
        std::fflush(stdout);
    }
    LINEAGE_OK(session.Close(*current));
}

}

/**
 * @brief Run both directions independently and remove only this test's scratch files.
 * @param argc Number of command-line arguments.
 * @param argv Optional depth or cycles or interrupt followed by the round count.
 * @return Nonzero if any decision or inspection failed.
 */
int main(int argc, char** argv) {
    const auto depth   = argc == 2 ? std::atoi(argv[1]) : 3;
    const bool cycling = argc == 3 && std::string_view(argv[1]) == "cycles";
    LINEAGE_CHECK(depth >= 1 && depth <= 4096);
#ifdef STRATA_TEST_FORK
    const bool interrupt = argc == 3 && std::string_view(argv[1]) == "interrupt";
    LINEAGE_CHECK(argc <= 2 || cycling || interrupt);
#else
    LINEAGE_CHECK(argc <= 2 || cycling);
#endif
    const auto root = std::filesystem::temp_directory_path() /
                      ("strata-lineage-" + std::to_string(std::random_device{}()));
    LINEAGE_CHECK(std::filesystem::create_directory(root));
#ifdef STRATA_TEST_FORK
    if (interrupt) {
        const auto count = std::atoi(argv[2]);
        LINEAGE_CHECK(count > 0 && count <= 100000);
        LINEAGE_CHECK(Cross(root / "template", 7, true, false, 2, count));
        LINEAGE_CHECK(std::filesystem::remove_all(root) > 0);
        return 0;
    }
#endif
    if (cycling || argc == 1) {
        const auto rounds = cycling ? std::atoi(argv[2]) : 19;
        LINEAGE_CHECK(rounds >= 1 && rounds <= 65536);
        Cycles(root / "repeated", rounds);
        if (cycling) {
            LINEAGE_CHECK(std::filesystem::remove_all(root) > 0);
            return 0;
        }
    }
    std::puts("depth,deep_first,reverse,pruned,deep,shallow,base,tag,doctor,result");
    bool success = true;
    for (int mask = 0; mask < 12; ++mask) {
        success &= Cross(root / std::to_string(mask), depth, mask & 1, mask & 2, mask / 4);
    }
    if (argc == 1) {
        Refused(root / "refused");
        for (int mask = 0; mask < 12; ++mask) {
            success &=
                Cross(root / ("tie-" + std::to_string(mask)), 1, mask & 1, mask & 2, mask / 4);
        }
    }
    LINEAGE_CHECK(std::filesystem::remove_all(root) > 0);
    return success ? 0 : 1;
}
