/**
 * @file merge-tree.cc
 * @brief Replay external namespace edits and emit complete byte images after recovery.
 */

#include "backend.h"
#include "workspace-fixture.h"

#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <random>

namespace {

using namespace XOS::Strata;
using Dev::Status;
using Dev::Workspace;
using Id = std::int64_t;

/**
 * @brief Fail before a partial export can be compared with a reference.
 * @param condition Expected invariant.
 * @param line Location of the failed operation.
 */
void Check(bool condition, int line) {
    if (!condition) {
        std::fprintf(stderr, "Tree merge failed on line %d, errno %d\n", line, errno);
        std::abort();
    }
}

#define STRATA_CHECK(expr) Check((expr), __LINE__)
#define STRATA_OK(expr) STRATA_CHECK((expr) == Status::SUCCESS)

/**
 * @brief Apply ordered changes to the current branch using either write interface.
 * @param work Checked out branch.
 * @param batch Enclosing transaction, or null for independent developer calls.
 * @return True for an intermediate deletion checkpoint.
 */
bool Changes(Workspace& work, Volume* batch) {
    /*
     * The driver supplies whitespace-free names and hexadecimal payloads so that
     * an empty file, an absent path and arbitrary binary bytes stay distinct.
     */
    std::string op, path, value;
    while (std::cin >> op && op != "commit" && op != "checkpoint") {
        STRATA_CHECK(static_cast<bool>(std::cin >> path));
        if (op == "mkdir") {
            STRATA_OK(work.CreateDirectory(path));
        } else if (op == "rm") {
            STRATA_OK(work.RemoveFile(path));
        } else if (op == "rmdir") {
            STRATA_OK(work.RemoveDirectory(path));
        } else if (op == "mv") {
            STRATA_CHECK(static_cast<bool>(std::cin >> value));
            STRATA_OK(work.Rename(path, value));
        } else {
            STRATA_CHECK(op == "write" && (std::cin >> value));
            if (value == "-") {
                value.clear();
            }
            STRATA_CHECK(value.size() % 2 == 0);
            std::vector<unsigned char> bytes(value.size() / 2);
            for (std::size_t i = 0; i < bytes.size(); ++i) {
                const auto* first   = value.data() + 2 * i;
                const auto  decoded = std::from_chars(first, first + 2, bytes[i], 16);
                STRATA_CHECK(decoded.ec == std::errc{} && decoded.ptr == first + 2);
            }
            if (batch) {
                const auto fd = batch->Open(path, O_CREAT | O_WRONLY | O_TRUNC);
                STRATA_CHECK(fd >= 0);
                if (!bytes.empty()) {
                    const auto written = batch->Write(fd, bytes.data(), bytes.size());
                    STRATA_CHECK(written >= 0 && static_cast<std::size_t>(written) == bytes.size());
                }
                STRATA_CHECK(batch->Close(fd) == 0);
            } else {
                STRATA_OK(work.WriteFile(path, bytes));
            }
        }
    }
    STRATA_CHECK(op == "commit" || op == "checkpoint");
    return op == "checkpoint";
}

/**
 * @brief Keep the same version boundaries with individually committed or grouped edits.
 * @param work Checked out branch.
 * @param removed Optional intermediate snapshot before recreating a directory.
 * @return Newly captured revision.
 */
Id Replay(Workspace& work, Id* removed = nullptr) {
    bool checkpoint = false;
    if (std::getenv("STRATA_TREE_BATCH")) {
        STRATA_CHECK(work.Native().Batch([&](Volume& volume) {
            checkpoint = Changes(work, &volume);
            return 0;
        }) == 0);
    } else {
        checkpoint = Changes(work, nullptr);
    }
    Id revision = 0;
    STRATA_OK(work.CreateVersion(revision));
    if (checkpoint) {
        STRATA_CHECK(removed != nullptr);
        *removed = revision;
        return Replay(work);
    }
    return revision;
}

/**
 * @brief Enumerate the entire visible namespace, including empty directories.
 * @param work Open workspace.
 * @param label Output view name for the independent reader.
 * @param revision Zero selects the live tree, positive selects a retained snapshot.
 */
void Export(Workspace& work, const char* label, Id revision = 0) {
    /*
     * Walk the public listings instead of consulting the input paths. This also
     * exposes unexpected aliases and leftover names following a subtree move.
     */
    constexpr char             digits[] = "0123456789abcdef";
    std::vector<std::string>   pending{"/"}, entries;
    std::vector<unsigned char> bytes;
    while (!pending.empty()) {
        auto folder = std::move(pending.back());
        pending.pop_back();
        STRATA_OK(revision ? work.At(revision).List(folder, entries) : work.List(folder, entries));
        for (const auto& name : entries) {
            const auto path = folder == "/" ? "/" + name : folder + "/" + name;
            Version    info;
            STRATA_OK(revision ? work.At(revision).Stat(path, info) : work.Stat(path, info));
            std::cout << label << '\t' << path << '\t';
            if ((info.mode_ & 0170000) == 0040000) {
                std::cout << "dir\n";
                pending.push_back(path);
                continue;
            }
            STRATA_OK(
                revision ? work.At(revision).ReadFile(path, bytes) : work.ReadFile(path, bytes));
            STRATA_CHECK(static_cast<Id>(bytes.size()) == info.size_);
            for (const auto byte : bytes) {
                std::cout << digits[byte >> 4] << digits[byte & 15];
            }
            std::cout << '\n';
        }
    }
}

}

/**
 * @brief Merge two independent edits and exercise the complete retained graph.
 * @return Zero only after successful reopen, collection, checkout and rollback.
 */
int main() {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    const auto root = std::filesystem::temp_directory_path() /
                      ("strata-tree-" + std::to_string(std::random_device{}()));
    STRATA_CHECK(std::filesystem::create_directory(root));
    const auto       file = root / "sample";
    WorkspaceFixture fixture;
    Workspace        work;
    STRATA_OK(fixture.Open(work, file, TestOptions(), true));
    const auto base = Replay(work);
    STRATA_OK(work.ForkBranch("left"));
    STRATA_OK(work.ForkBranch("right"));
    STRATA_OK(work.CheckoutBranch("left"));
    Id         removedLeft = 0, removedRight = 0;
    const auto left = Replay(work, &removedLeft);
    STRATA_OK(work.CheckoutBranch("right"));
    const auto right = Replay(work, &removedRight);

    /*
     * Merge into an inactive destination. A rejected merge must not create a
     * snapshot or change either branch head, even after GC and a cold open.
     */
    BranchResult result;
    const auto   status   = work.MergeBranch("left", "right", result);
    const bool   conflict = status == Status::CONFLICT;
    STRATA_CHECK(
        (conflict || status == Status::SUCCESS) && result.base_ == base &&
        result.previous_ == left && result.source_ == right);
    STRATA_CHECK(conflict ? result.head_ == left : result.head_ > right);
    std::cout << (conflict ? "conflict" : "clean") << '\t' << result.conflict_count_;
    for (const auto& path : result.conflicts_) {
        std::cout << '\t' << path;
    }
    std::cout << '\n';
    STRATA_OK(work.Flush());
    STRATA_OK(work.TriggerGc());
    STRATA_OK(work.WaitForGc());
    STRATA_OK(work.Compact());
    STRATA_OK(fixture.Close(work));

    Workspace again;
    STRATA_OK(fixture.Open(again, file, TestOptions(), false));
    Branch branch;
    STRATA_OK(again.GetBranch("left", branch));
    STRATA_CHECK(!branch.active_ && branch.head_ == result.head_);
    STRATA_OK(again.GetBranch("right", branch));
    STRATA_CHECK(branch.active_ && branch.head_ == right);
    std::vector<Snapshot> history;
    STRATA_OK(again.GetVersions(history));
    const std::size_t extra = (removedLeft != 0) + (removedRight != 0);
    STRATA_CHECK(history.size() == (conflict ? 3 : 4) + extra);
    if (removedLeft) {
        Export(again, "removed-left", removedLeft);
    }
    if (removedRight) {
        Export(again, "removed-right", removedRight);
    }
    Export(again, "base", base);
    Export(again, "left", left);
    Export(again, "right", right);
    Export(again, "active");
    Export(again, "merged", result.head_);
    STRATA_OK(again.CheckoutBranch("left"));
    Export(again, "checkout");
    STRATA_OK(again.Rollback(base));
    Export(again, "rollback");
    STRATA_OK(again.Rollback(result.head_));
    Export(again, "restored");
    STRATA_OK(again.VerifyStorage());
    STRATA_OK(fixture.Close(again));
    STRATA_CHECK(std::filesystem::remove_all(root) > 0);
    return 0;
}
