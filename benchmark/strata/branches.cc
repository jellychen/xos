/**
 * @file branches.cc
 * @brief Public C++ branch operations, cross-branch retention, restart and SDK comparison.
 */

#include "backend.h"
#include "workspace-fixture.h"

#include "../../components/strata/fs/branch-rules.h"
#include "../../components/strata/fs/branch-text.h"
#include "../../components/strata/fs/dev-cxx.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <random>
#include <set>
#include <thread>

#ifdef STRATA_TEST_FORK
#include "receipt-io.h"
#include "../../components/strata/fs/database/storage.h"

#include <csignal>
#include <poll.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace {

using namespace XOS::Strata;
using Dev::Status;
using Dev::Workspace;
using Path  = std::filesystem::path;
using Bytes = std::vector<unsigned char>;
using Id    = std::int64_t;

/**
 * @brief Identify the first incorrect public operation.
 * @param valid Expected condition.
 * @param line Source line of the check.
 */
void Check(bool valid, int line) {
    if (!valid) {
        std::fprintf(stderr, "Branch check failed at %d, errno %d\n", line, errno);
        std::abort();
    }
}

#define STRATA_CHECK(expr) Check((expr), __LINE__)
#define STRATA_OK(expr) STRATA_CHECK((expr) == Status::SUCCESS)

/**
 * @brief Check every byte of an exact historical file without checking out that branch.
 * @param workspace Open workspace.
 * @param id Immutable commit.
 * @param path Expected path.
 * @param expected Complete reference contents.
 */
void Expect(Workspace& workspace, Id id, const std::string& path, std::string_view expected) {
    Bytes bytes;
    STRATA_OK(workspace.At(id).ReadFile(path, bytes));
    STRATA_CHECK(
        std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()) == expected);
}

/**
 * @brief Cover adjacent edits, insertions, Unicode wildcards and bounded large-file alignment.
 */
void Reconcile() {
    using Detail::LastWriter;
    using Detail::MergeLines;
    std::string out;
    STRATA_CHECK(!MergeLines("a\nb\n", "x\nb\n", "a\ny\n", out));
    STRATA_CHECK(MergeLines("a\nb\nc", "b\nc", "a\nb\nz\nc", out));
    STRATA_CHECK(out == "b\nz\nc");
    STRATA_CHECK(MergeLines("a\r\nb\r\n", "A\r\nb\r\n", "a\r\nb\r\nc", out));
    STRATA_CHECK(out == "A\r\nb\r\nc");
    STRATA_CHECK(!MergeLines("", "left", "right", out));
    STRATA_CHECK(MergeLines("", "same", "same", out) && out == "same");

    std::string base, left, right, expected;
    for (int i = 0; i < 4096; ++i) {
        const std::string line = i % 3 ? std::to_string(i) + "\n" : "separator\n";
        base.append(line);
        const auto a = i == 4 || i == 4090;
        const auto b = i == 14 || i == 2900;
        left.append(a ? "one\n" : line);
        right.append(b ? "two\n" : line);
        expected.append(a ? "one\n" : b ? "two\n" : line);
    }
    STRATA_CHECK(MergeLines(base, left, right, out) && out == expected);
    STRATA_CHECK(!MergeLines(base, left, "other\n" + left.substr(0, 1), out));
    STRATA_CHECK(LastWriter({"**/?.txt"}, "/docs/猫.txt"));
    STRATA_CHECK(!LastWriter({"!private/", "*.txt"}, "/private/draft.txt"));
    STRATA_CHECK(LastWriter({"one/**/two"}, "/one/two/a"));
    STRATA_CHECK(!LastWriter({"/one/*/two"}, "/one/a/b/two"));
    STRATA_CHECK(!LastWriter({"/", "!"}, "/any"));
}

/**
 * @brief A content change creates a merge version. A deletion-only descendant can advance directly.
 * @param file Fresh test volume.
 */
void Descendants(const Path& file) {
    Workspace    work;
    BranchResult report;
    Id           base = 0, incoming = 0, removed = 0;
    STRATA_OK(work.Open(file, TestOptions()));
    STRATA_OK(work.WriteFile("/item", "original"));
    STRATA_OK(work.CreateVersion(base));
    STRATA_OK(work.ForkBranch("left"));
    STRATA_OK(work.ForkBranch("right"));
    STRATA_OK(work.CheckoutBranch("right"));
    STRATA_OK(work.WriteFile("/item", "changed"));
    STRATA_OK(work.CreateVersion(incoming));
    STRATA_OK(work.MergeBranch("left", "right", report));
    STRATA_CHECK(report.head_ > incoming && !report.fast_forward_ && !report.unchanged_);
    Expect(work, report.head_, "/item", "changed");
    Expect(work, base, "/item", "original");
    STRATA_OK(work.ForkBranch("erase", "left"));
    STRATA_OK(work.CheckoutBranch("erase"));
    STRATA_OK(work.RemoveFile("/item"));
    STRATA_OK(work.CreateVersion(removed));
    STRATA_OK(work.MergeBranch("left", "erase", report));
    STRATA_CHECK(report.fast_forward_ && report.head_ == removed);
    STRATA_OK(work.CheckoutBranch("left"));
    Version entry;
    STRATA_CHECK(work.Stat("/item", entry) == Status::NOT_FOUND);
    STRATA_OK(work.VerifyStorage());
    STRATA_OK(work.Shutdown());
}

/**
 * @brief Resolve a modified move against a separate replacement of its old subtree.
 * @param path Fresh volume for two merge directions and a cold read after compaction.
 */
void DisplacedMove(const Path& path) {
    WorkspaceFixture session;
    Workspace        work;
    const auto       options = TestOptions();
    STRATA_OK(session.Open(work, path, options, true));
    Id base = 0, fresh = 0, moved = 0;
    STRATA_OK(work.CreateDirectory("/docs"));
    STRATA_OK(work.CreateDirectory("/docs/sub"));
    STRATA_OK(work.WriteFile("/docs/sub/in", "old"));
    STRATA_OK(work.CreateVersion(base));
    STRATA_OK(work.ForkBranch("fresh"));
    STRATA_OK(work.ForkBranch("moved"));
    STRATA_OK(work.CheckoutBranch("fresh"));
    STRATA_OK(work.RemoveFile("/docs/sub/in"));
    STRATA_OK(work.RemoveDirectory("/docs/sub"));
    STRATA_OK(work.RemoveDirectory("/docs"));
    STRATA_OK(work.CreateDirectory("/docs"));
    STRATA_OK(work.CreateDirectory("/docs/sub"));
    STRATA_OK(work.WriteFile("/docs/sub/in", "new"));
    STRATA_OK(work.CreateVersion(fresh));
    STRATA_OK(work.CheckoutBranch("moved"));
    STRATA_OK(work.Rename("/docs/sub/in", "/out"));
    STRATA_OK(work.WriteFile("/out", "modified"));
    STRATA_OK(work.CreateVersion(moved));

    BranchResult result;
    STRATA_OK(work.MergeBranch("fresh", "moved", result, {.into_ = "onto-fresh"}));
    const auto    joined = result.head_;
    BranchOptions request{.expected_ = moved, .expected_source_ = fresh, .into_ = "resolved"};
    STRATA_CHECK(work.MergeBranch("moved", "fresh", result, request) == Status::CONFLICT);
    const std::vector<std::string> conflicts{"/docs/sub/in", "/out"};
    STRATA_CHECK(result.conflict_count_ == 2 && result.conflicts_ == conflicts);
    request.choices_ = {
        {"/docs/sub/in", Resolution::TAKE_SOURCE, {}}
    };
    STRATA_CHECK(work.MergeBranch("moved", "fresh", result, request) == Status::CONFLICT);
    STRATA_CHECK(result.conflict_count_ == 1 && result.conflicts_.front() == "/out");
    request.choices_.push_back({"/out", Resolution::KEEP_DESTINATION, {}});
    STRATA_OK(work.MergeBranch("moved", "fresh", result, request));
    const auto kept                     = result.head_;
    request.into_                       = "take";
    request.choices_.back().resolution_ = Resolution::TAKE_SOURCE;
    STRATA_OK(work.MergeBranch("moved", "fresh", result, request));
    const auto removed = result.head_;
    STRATA_OK(work.Flush());
    STRATA_OK(work.Compact());
    STRATA_OK(session.Close(work));

    Workspace reader;
    STRATA_OK(session.Open(reader, path, options, false));
    Version absent;
    Expect(reader, base, "/docs/sub/in", "old");
    Expect(reader, moved, "/out", "modified");
    STRATA_CHECK(reader.At(moved).Stat("/docs/sub/in", absent) == Status::NOT_FOUND);
    for (const auto id : {fresh, joined, kept, removed}) {
        Expect(reader, id, "/docs/sub/in", "new");
    }
    for (const auto id : {joined, kept}) {
        Expect(reader, id, "/out", "modified");
    }
    STRATA_CHECK(reader.At(removed).Stat("/out", absent) == Status::NOT_FOUND);
    STRATA_OK(reader.VerifyStorage());
    STRATA_OK(session.Close(reader));
}

/**
 * @brief Replacing a directory can change the carrier of an unchanged child name.
 * @param path Fresh private volume, either independent or named.
 */
void RecreatedDirectory(const Path& path) {
    WorkspaceFixture session;
    Workspace        work;
    const auto       options = TestOptions();
    STRATA_OK(session.Open(work, path, options, true));
    Id base = 0, removed = 0, fresh = 0, changed = 0, extended = 0;
    STRATA_OK(work.CreateDirectory("/docs"));
    STRATA_OK(work.WriteFile("/docs/draft", "a\nb\nc\n"));
    STRATA_OK(work.WriteFile("/docs/keep", "prior"));
    STRATA_OK(work.CreateVersion(base));
    STRATA_OK(work.ForkBranch("new"));
    STRATA_OK(work.ForkBranch("edit"));
    STRATA_OK(work.CheckoutBranch("new"));
    STRATA_OK(work.RemoveFile("/docs/draft"));
    STRATA_OK(work.RemoveFile("/docs/keep"));
    STRATA_OK(work.RemoveDirectory("/docs"));
    STRATA_OK(work.CreateVersion(removed));
    STRATA_OK(work.CreateDirectory("/docs"));
    STRATA_OK(work.WriteFile("/docs/draft", "A\nb\nc\n"));
    STRATA_OK(work.CreateVersion(fresh));
    STRATA_OK(work.CheckoutBranch("edit"));
    STRATA_OK(work.WriteFile("/docs/draft", "a\nb\nC\n"));
    STRATA_OK(work.CreateVersion(changed));
    BranchResult result;
    STRATA_OK(work.MergeBranch("new", "edit", result, {.into_ = "onto-new"}));
    const auto destination = result.head_;
    STRATA_OK(work.MergeBranch("edit", "new", result, {.into_ = "from-new"}));
    const auto source = result.head_;
    STRATA_OK(work.WriteFile("/docs/more", "added"));
    STRATA_OK(work.CreateVersion(extended));
    STRATA_OK(work.MergeBranch("new", "edit", result, {.into_ = "listing"}));
    const auto listing = result.head_;
    STRATA_OK(work.Flush());
    STRATA_OK(work.Compact());
    STRATA_OK(session.Close(work));

    Workspace again;
    STRATA_OK(session.Open(again, path, options, false));
    Version old, replacement, absent;
    STRATA_OK(again.At(base).Stat("/docs", old));
    STRATA_CHECK(again.At(removed).Stat("/docs", absent) == Status::NOT_FOUND);
    STRATA_OK(again.At(fresh).Stat("/docs", replacement));
    STRATA_CHECK(old.identity_ && replacement.identity_ && old.identity_ != replacement.identity_);
    Expect(again, base, "/docs/draft", "a\nb\nc\n");
    Expect(again, fresh, "/docs/draft", "A\nb\nc\n");
    Expect(again, changed, "/docs/draft", "a\nb\nC\n");
    Expect(again, extended, "/docs/more", "added");
    Expect(again, destination, "/docs/draft", "A\nb\nc\n");
    Expect(again, source, "/docs/draft", "A\nb\nC\n");
    Expect(again, listing, "/docs/draft", "A\nb\nC\n");
    Expect(again, listing, "/docs/more", "added");
    for (const auto id : {destination, source, listing}) {
        STRATA_CHECK(again.At(id).Stat("/docs/keep", absent) == Status::NOT_FOUND);
    }
    STRATA_OK(again.VerifyStorage());
    STRATA_OK(session.Close(again));
}

/**
 * @brief Rebinding a direct child and dropping its parent have asymmetric merge results.
 * @param path Fresh standalone or shared workspace container.
 */
void RemovedParent(const Path& path) {
    WorkspaceFixture session;
    Workspace        work;
    const auto       options = TestOptions();
    STRATA_OK(session.Open(work, path, options, true));
    Id base = 0, deleted = 0, replaced = 0;
    STRATA_OK(work.CreateDirectory("/docs"));
    STRATA_OK(work.CreateDirectory("/docs/sub"));
    STRATA_OK(work.WriteFile("/docs/sub/in", "original"));
    STRATA_OK(work.WriteFile("/docs/peer", "sibling"));
    STRATA_OK(work.CreateVersion(base));
    STRATA_OK(work.ForkBranch("delete"));
    STRATA_OK(work.ForkBranch("rebuild"));
    STRATA_OK(work.CheckoutBranch("delete"));
    STRATA_OK(work.RemoveFile("/docs/sub/in"));
    STRATA_OK(work.RemoveDirectory("/docs/sub"));
    STRATA_OK(work.RemoveFile("/docs/peer"));
    STRATA_OK(work.RemoveDirectory("/docs"));
    STRATA_OK(work.CreateVersion(deleted));
    STRATA_OK(work.CheckoutBranch("rebuild"));
    STRATA_OK(work.RemoveFile("/docs/sub/in"));
    STRATA_OK(work.RemoveDirectory("/docs/sub"));
    STRATA_OK(work.CreateDirectory("/docs/sub"));
    STRATA_OK(work.WriteFile("/docs/sub/in", "replacement"));
    STRATA_OK(work.CreateVersion(replaced));

    BranchResult result;
    STRATA_OK(work.MergeBranch("delete", "rebuild", result, {.into_ = "empty-parent"}));
    const auto empty = result.head_;
    STRATA_OK(work.MergeBranch("rebuild", "delete", result, {.into_ = "no-parent"}));
    const auto missing = result.head_;
    STRATA_OK(work.Flush());
    STRATA_OK(work.Compact());
    STRATA_OK(session.Close(work));

    Workspace reader;
    STRATA_OK(session.Open(reader, path, options, false));
    Version original, parent;
    STRATA_OK(reader.At(base).Stat("/docs", original));
    STRATA_OK(reader.At(empty).Stat("/docs", parent));
    STRATA_CHECK(original.identity_ && original.identity_ == parent.identity_);
    std::vector<std::string> children;
    STRATA_OK(reader.At(empty).List("/docs", children));
    STRATA_CHECK(children.empty());
    for (auto id : {deleted, missing}) {
        STRATA_CHECK(reader.At(id).Stat("/docs", parent) == Status::NOT_FOUND);
    }
    Expect(reader, base, "/docs/sub/in", "original");
    Expect(reader, replaced, "/docs/sub/in", "replacement");
    Expect(reader, replaced, "/docs/peer", "sibling");
    STRATA_OK(reader.VerifyStorage());
    STRATA_OK(session.Close(reader));
}

/**
 * @brief Follow the original file across directories in both merge directions.
 * @param path Fresh test volume.
 */
void MoveAndEdit(const Path& path) {
    Workspace work;
    STRATA_OK(work.Open(path, TestOptions()));
    Id          base = 0, moved = 0, edited = 0;
    const Bytes original(131073, 0x5b);
    auto        bytes = original;
    bytes[65535]      = 0;
    bytes[65536]      = 0xee;
    STRATA_OK(work.CreateDirectory("/src"));
    STRATA_OK(work.CreateDirectory("/dest"));
    STRATA_OK(work.WriteFile("/src/data", original));
    STRATA_OK(work.CreateVersion(base));
    STRATA_OK(work.ForkBranch("move"));
    STRATA_OK(work.ForkBranch("edit"));
    STRATA_OK(work.CheckoutBranch("move"));
    STRATA_OK(work.Rename("/src/data", "/dest/item"));
    STRATA_OK(work.CreateVersion(moved));
    STRATA_OK(work.CheckoutBranch("edit"));
    STRATA_OK(work.WriteFile("/src/data", bytes));
    STRATA_OK(work.CreateVersion(edited));
    BranchResult result;
    STRATA_OK(work.MergeBranch("move", "edit", result, {.into_ = "forward"}));
    const auto forward = result.head_;
    STRATA_OK(work.MergeBranch("edit", "move", result, {.into_ = "reverse"}));
    STRATA_OK(work.Compact());
    STRATA_OK(work.Shutdown());
    Workspace reopened;
    STRATA_OK(reopened.Open(path, TestOptions()));
    Bytes actual;
    for (auto id : {forward, result.head_}) {
        Version absent;
        STRATA_CHECK(reopened.At(id).Stat("/src/data", absent) == Status::NOT_FOUND);
        STRATA_OK(reopened.At(id).ReadFile("/dest/item", actual));
        STRATA_CHECK(actual == bytes);
    }
    STRATA_OK(reopened.At(base).ReadFile("/src/data", actual));
    STRATA_CHECK(actual == original);
    STRATA_OK(reopened.At(moved).ReadFile("/dest/item", actual));
    STRATA_CHECK(actual == original);
    STRATA_OK(reopened.At(edited).ReadFile("/src/data", actual));
    STRATA_CHECK(actual == bytes);
    STRATA_OK(reopened.VerifyStorage());
    STRATA_OK(reopened.Shutdown());
}

/**
 * @brief Reconcile a moved binary under explicit choices and unrelated subtree policies.
 * @param path Fresh private volume.
 */
void ResolveMoved(const Path& path) {
    Workspace work;
    STRATA_OK(work.Open(path, TestOptions()));
    Id base = 0, first = 0, second = 0;
    STRATA_OK(work.CreateDirectory("/src"));
    STRATA_OK(work.WriteFile("/src/item", "base"));
    STRATA_OK(work.CreateVersion(base));
    STRATA_OK(work.ForkBranch("local"));
    STRATA_OK(work.ForkBranch("remote"));
    STRATA_OK(work.CheckoutBranch("local"));
    STRATA_OK(work.WriteFile("/src/item", std::string_view("a\0b", 3)));
    STRATA_OK(work.CreateVersion(first));
    STRATA_OK(work.CheckoutBranch("remote"));
    STRATA_OK(work.Rename("/src", "/next"));
    STRATA_OK(work.WriteFile("/next/item", std::string_view("x\0y", 3)));
    STRATA_OK(work.CreateVersion(second));

    /*
     * A conflicted move reports the path visible to the destination. Retrying
     * with that same name must read bytes from the source's physical name.
     */
    BranchOptions options{
        .expected_        = first,
        .expected_source_ = second,
        .into_            = "joint",
        .units_           = {{"/unrelated"}}};
    BranchResult result;
    STRATA_CHECK(work.MergeBranch("local", "remote", result, options) == Status::CONFLICT);
    STRATA_CHECK(result.conflict_count_ == 1 && result.conflicts_.front() == "/src/item");
    options.choices_ = {
        {"/src/item", Resolution::KEEP_BOTH, "/next/item"}
    };
    STRATA_CHECK(work.MergeBranch("local", "remote", result, options) == Status::ALREADY_EXISTS);
    options.choices_.front().save_as_ = "/next/copy";
    STRATA_OK(work.MergeBranch("local", "remote", result, options));
    const auto joint = result.head_;
    options.into_    = "source";
    options.choices_ = {
        {"/src/item", Resolution::TAKE_SOURCE, {}}
    };
    STRATA_OK(work.MergeBranch("local", "remote", result, options));
    const auto source = result.head_;
    options.into_     = "destination";
    options.choices_  = {
        {"/src/item", Resolution::KEEP_DESTINATION, {}}
    };
    STRATA_OK(work.MergeBranch("local", "remote", result, options));
    STRATA_OK(work.Compact());
    STRATA_OK(work.Shutdown());

    Workspace check;
    STRATA_OK(check.Open(path, TestOptions()));
    Expect(check, base, "/src/item", "base");
    Expect(check, first, "/src/item", std::string_view("a\0b", 3));
    Expect(check, second, "/next/item", std::string_view("x\0y", 3));
    Expect(check, joint, "/next/item", std::string_view("a\0b", 3));
    Expect(check, joint, "/next/copy", std::string_view("x\0y", 3));
    Expect(check, source, "/next/item", std::string_view("x\0y", 3));
    Expect(check, result.head_, "/next/item", std::string_view("a\0b", 3));
    for (const auto id : {joint, source, result.head_}) {
        Version absent;
        STRATA_CHECK(check.At(id).Stat("/src/item", absent) == Status::NOT_FOUND);
    }
    STRATA_OK(check.VerifyStorage());
    STRATA_OK(check.Shutdown());
}

/**
 * @brief Keep the total accurate after a structural conflict fills part of a bounded report.
 * @param path New test volume.
 */
void CountConflicts(const Path& path) {
    constexpr unsigned kFiles = 31;
    Workspace          work;
    STRATA_OK(work.Open(path, TestOptions()));
    STRATA_OK(work.CreateDirectory("/original"));
    STRATA_OK(work.WriteFile("/original/item", "stable"));
    Id base = 0, left = 0, right = 0;
    STRATA_OK(work.CreateVersion(base));
    STRATA_OK(work.ForkBranch("left"));
    STRATA_OK(work.ForkBranch("right"));
    for (const std::string branch : {"left", "right"}) {
        STRATA_OK(work.CheckoutBranch(branch));
        STRATA_OK(work.Rename("/original", "/" + branch));
        for (unsigned i = 0; i < kFiles; ++i) {
            STRATA_OK(work.WriteFile("/file-" + std::to_string(i), branch));
        }
        STRATA_OK(work.CreateVersion(branch == "left" ? left : right));
    }

    /*
     * A disagreement on the parent is one conflict, regardless of how many
     * descendants move. All unrelated add/add conflicts must also be counted.
     */
    BranchResult result;
    STRATA_CHECK(work.MergeBranch("left", "right", result) == Status::CONFLICT);
    STRATA_CHECK(
        result.head_ == left && result.source_ == right && result.conflict_count_ == 1 + kFiles &&
        result.conflicts_.size() == 20);
    std::set<std::string> unique(result.conflicts_.begin(), result.conflicts_.end());
    STRATA_CHECK(unique.size() == 20 && unique.contains("/left"));
    Expect(work, base, "/original/item", "stable");
    Expect(work, left, "/left/item", "stable");
    Expect(work, right, "/right/item", "stable");
    STRATA_OK(work.Shutdown());
}

/**
 * @brief Protect images, arbitrary binary content, and text explicitly marked opaque.
 * @param file Fresh test volume.
 */
void Media(const Path& file) {
    const Bytes base(3 * 65536, 17);
    auto        left = base, right = base;
    left[4]       = 0;
    right[131111] = 255;
    Workspace    workspace;
    Id           first = 0, second = 0, original = 0;
    BranchResult report;
    STRATA_OK(workspace.Open(file, TestOptions()));
    STRATA_OK(workspace.WriteFile("/clip.mp4", base));
    STRATA_OK(workspace.WriteFile("/opaque", "one\ntwo\n"));
    STRATA_OK(workspace.WriteFile("/bad", std::string_view("\xff\nx\n", 4)));
    STRATA_OK(workspace.WriteFile("/image.JPG", std::string_view("one\0two\n", 8)));
    STRATA_OK(workspace.CreateVersion(original));
    STRATA_OK(workspace.ForkBranch("a"));
    STRATA_OK(workspace.ForkBranch("b"));
    STRATA_OK(workspace.CheckoutBranch("a"));
    STRATA_OK(workspace.WriteFile("/clip.mp4", left));
    STRATA_OK(workspace.WriteFile("/opaque", "ONE\ntwo\n"));
    STRATA_OK(workspace.WriteFile("/image.JPG", std::string_view("ONE\0two\n", 8)));
    STRATA_OK(workspace.WriteFile("/bad", std::string_view("\xfe\nx\n", 4)));
    STRATA_OK(workspace.CreateVersion(first));
    STRATA_OK(workspace.CheckoutBranch("b"));
    STRATA_OK(workspace.WriteFile("/clip.mp4", right));
    STRATA_OK(workspace.WriteFile("/opaque", "one\nTWO\n"));
    STRATA_OK(workspace.WriteFile("/image.JPG", std::string_view("one\0TWO\n", 8)));
    STRATA_OK(workspace.WriteFile("/bad", std::string_view("\xff\ny\n", 4)));
    STRATA_OK(workspace.CreateVersion(second));
    BranchOptions options{
        .expected_ = first, .expected_source_ = second, .binary_paths_ = {"/opaque"}};
    STRATA_CHECK(workspace.MergeBranch("a", "b", report, options) == Status::CONFLICT);
    STRATA_CHECK(report.conflict_count_ == 4 && report.head_ == first && report.source_ == second);
    options.choices_ = {
        { "/clip.mp4",        Resolution::KEEP_BOTH,       "/opaque"},
        {   "/opaque", Resolution::KEEP_DESTINATION,              {}},
        {      "/bad",      Resolution::TAKE_SOURCE,              {}},
        {"/image.JPG",        Resolution::KEEP_BOTH, "/incoming.jpg"}
    };
    STRATA_CHECK(workspace.MergeBranch("a", "b", report, options) == Status::ALREADY_EXISTS);
    options.choices_[0].save_as_ = "/incoming.mp4";
    options.expected_source_     = first;
    STRATA_CHECK(workspace.MergeBranch("a", "b", report, options) == Status::CONFLICT);
    options.expected_source_ = second;
    STRATA_OK(workspace.MergeBranch("a", "b", report, options));
    const auto merged = report.head_;
    STRATA_OK(workspace.CheckoutBranch("a"));
    STRATA_OK(workspace.Compact());
    STRATA_OK(workspace.Shutdown());
    Workspace reopened;
    STRATA_OK(reopened.Open(file, TestOptions()));
    Bytes actual;
    STRATA_OK(reopened.At(merged).ReadFile("/clip.mp4", actual));
    STRATA_CHECK(actual == left);
    STRATA_OK(reopened.At(merged).ReadFile("/incoming.mp4", actual));
    STRATA_CHECK(actual == right);
    Expect(reopened, merged, "/image.JPG", std::string_view("ONE\0two\n", 8));
    Expect(reopened, merged, "/incoming.jpg", std::string_view("one\0TWO\n", 8));
    Expect(reopened, merged, "/opaque", "ONE\ntwo\n");
    Expect(reopened, merged, "/bad", std::string_view("\xff\ny\n", 4));
    STRATA_OK(reopened.VerifyStorage());
    STRATA_OK(reopened.Shutdown());
}

/**
 * @brief Measure the same six branch calls as the Rust reference, with setup outside timing.
 * @param file Single fresh volume.
 */
void Measure(const Path& file) {
    using Clock             = std::chrono::steady_clock;
    constexpr int    kPairs = 16;
    WorkspaceFixture session;
    Workspace        work;
    Id               head = 0;
    STRATA_OK(session.Open(work, file, TestOptions(), true));
    STRATA_OK(work.WriteFile("/initial", "root"));
    STRATA_OK(work.CreateVersion(head));
    std::puts("trial,operation,count,ops_s");
    for (int run = 0; run < 3; ++run) {
        std::array<double, 6> durations{};
        auto                  time = [&](unsigned operation, const auto& action) {
            const auto start  = Clock::now();
            const auto status = action();
            durations[operation] += std::chrono::duration<double>(Clock::now() - start).count();
            STRATA_OK(status);
        };
        for (int i = 0; i < kPairs; ++i) {
            const auto                       suffix = std::to_string(run * kPairs + i);
            const std::array<std::string, 2> names{"a" + suffix, "b" + suffix};
            for (const auto& name : names) {
                time(0, [&] { return work.ForkBranch(name); });
            }
            Branch branch;
            for (const auto& name : names) {
                time(1, [&] { return work.GetBranch(name, branch); });
                STRATA_CHECK(branch.head_ == head);
            }
            std::vector<Branch> branches;
            time(2, [&] { return work.ListBranches(branches); });
            STRATA_CHECK(branches.size() == 3);
            for (const auto& name : names) {
                STRATA_OK(work.CheckoutBranch(name));
                STRATA_OK(work.WriteFile("/" + name, name));
                Id ignored = 0;
                STRATA_OK(work.CreateVersion(ignored));
            }
            BranchResult result;
            time(3, [&] { return work.MergeBranch(names[0], names[1], result); });
            STRATA_CHECK(result.head_ > head && result.base_ == head);
            time(4, [&] { return work.PublishBranch(names[0], result); });
            head = result.head_;
            STRATA_OK(work.CheckoutBranch("main"));
            for (const auto& name : names) {
                time(5, [&] { return work.RemoveBranch(name); });
                Expect(work, head, "/" + name, name);
            }
        }
        STRATA_OK(work.Flush());
        constexpr const char* kNames[] = {"fork", "get", "list", "merge", "publish", "remove"};
        for (unsigned i = 0; i < durations.size(); ++i) {
            const int count = i == 0 || i == 1 || i == 5 ? 2 * kPairs : kPairs;
            std::printf("%d,%s,%d,%.3f\n", run + 1, kNames[i], count, count / durations[i]);
        }
        std::fflush(stdout);
    }
    STRATA_OK(session.Close(work));
    Workspace verify;
    STRATA_OK(session.Open(verify, file, TestOptions(), false));
    Branch row;
    STRATA_OK(verify.GetBranch("main", row));
    STRATA_CHECK(row.head_ == head);
    for (int i = 0; i < 3 * kPairs; ++i) {
        for (const auto* prefix : {"a", "b"}) {
            const auto name = prefix + std::to_string(i);
            Expect(verify, head, "/" + name, name);
        }
    }
    STRATA_OK(verify.VerifyStorage());
    STRATA_OK(session.Close(verify));
}

#ifdef STRATA_TEST_FORK
using Image = std::map<std::string, std::string_view>;

/**
 * @brief Compare every file and directory against an independent immutable tree.
 * @param work Reopened workspace.
 * @param id Retained snapshot number.
 * @param image Expected regular files. These fixtures have no empty directories.
 */
void CheckImage(Workspace& work, Id id, const Image& image) {
    std::map<std::string, std::set<std::string>> folders;
    for (const auto& [path, data] : image) {
        Expect(work, id, path, data);
        auto end = path.size();
        while (end > 1) {
            const auto slash = path.rfind('/', end - 1);
            STRATA_CHECK(slash != std::string::npos);
            auto& entries = folders[path.substr(0, slash ? slash : 1)];
            entries.emplace(path.substr(slash + 1, end - slash - 1));
            end = slash;
        }
    }

    /*
     * Equality of the complete listings excludes stale old names, including
     * unexpected files that a test of the expected bytes alone would miss.
     */
    for (const auto& [folder, expected] : folders) {
        std::vector<std::string> actual;
        STRATA_OK(work.At(id).List(folder, actual));
        STRATA_CHECK(std::ranges::equal(actual, expected));
    }
}

/**
 * @brief Kill private child processes during a divergent merge, including after explicit flush.
 * @param root Test-only directory.
 * @param count Number of processes to kill.
 * @param seed Reproducible timing sequence.
 * @param sweep Calibrate and interrupt every host I/O in the merge and its barrier.
 */
void Interrupted(const Path& root, int count = 48, unsigned seed = 1516, bool sweep = false) {
    const auto original = root / "control";
    Id         base = 0, first = 0, second = 0;
    auto       options = TestOptions();
    if (sweep) {
        /*
         * Keep the calibrated sequence deterministic. Random-delay trials retain
         * the shipping timers and independently cover maintenance races.
         */
        options.writeback_interval_ms_ = 0;
        options.gc_interval_ms_        = 0;
    }
    Image initial{
        {"/doc", "start\nanchor\nend"},
        {"/clip", std::string_view("x\0z", 3)},
        {"/draft/keep", "a\nb\nc"},
        {"/draft/old", "gone"},
        {"/shared", "original"}
    };
    Image local{
        {"/doc", "left\nanchor\nend"},
        {"/clip", std::string_view("a\0z", 3)},
        {"/base", "first"},
        {"/notes/keep", "A\nb\nc"},
        {"/notes/old", "gone"},
        {"/local", "original"}
    };
    Image remote{
        {"/doc", "start\nanchor\nright"},
        {"/clip", std::string_view("x\0b", 3)},
        {"/new", "second"},
        {"/another", "third"},
        {"/draft/keep", "a\nb\nC"},
        {"/draft/add", "added"},
        {"/remote", "changed"}
    };
    Image merged{
        {"/doc", "left\nanchor\nright"},
        {"/clip", std::string_view("a\0z", 3)},
        {"/incoming", std::string_view("x\0b", 3)},
        {"/base", "first"},
        {"/new", "second"},
        {"/another", "third"},
        {"/notes/keep", "A\nb\nC"},
        {"/notes/add", "added"},
        {"/local", "changed"},
        {"/remote", "changed"}
    };
    /*
     * Exercise opposite merge directions in one transaction. A torn merge
     * must never expose only one rebuilt tree or a resurrected retired file.
     */
    const bool recreate = std::getenv("STRATA_TEST_RECREATED") != nullptr;
    if (recreate) {
        for (const auto& side : {std::string("/fresh-left"), std::string("/fresh-right")}) {
            initial[side + "/note"] = "a\nb\nc\n";
            initial[side + "/old"]  = "retired";
        }
        local["/fresh-left/note"]   = "A\nb\nc\n";
        local["/fresh-right/note"]  = "a\nb\nC\n";
        local["/fresh-right/old"]   = "retired";
        remote["/fresh-left/note"]  = "a\nb\nC\n";
        remote["/fresh-left/old"]   = "retired";
        remote["/fresh-right/note"] = "A\nb\nc\n";
        merged["/fresh-left/note"]  = "A\nb\nc\n";
        merged["/fresh-right/note"] = "A\nb\nC\n";
    }
    /*
     * Move a modified file out of a directory rebuilt by the other branch.
     * Reverse the roles on a second subtree and resolve both reported names.
     * The anchor keeps the original subdirectory observable after the move.
     */
    const bool displaced = std::getenv("STRATA_TEST_DISPLACED") != nullptr;
    if (displaced) {
        for (const auto& side : {std::string("/local-tree"), std::string("/remote-tree")}) {
            initial[side + "/sub/in"] = "old";
            for (auto* image : {&initial, &local, &remote, &merged}) {
                (*image)[side + "/sub/anchor"] = "anchor";
            }
            merged[side + "/sub/in"] = "fresh";
        }
        local["/local-tree/sub/in"]   = "fresh";
        local["/saved"]               = "changed";
        remote["/remote-tree/sub/in"] = "fresh";
        remote["/outside"]            = "changed";
        merged["/saved"]              = "changed";
        merged["/outside"]            = "changed";
    }
    {
        WorkspaceFixture session;
        Workspace        work;
        STRATA_OK(session.Open(work, original, options, true));
        if (displaced) {
            for (const auto& side : {std::string("/local-tree"), std::string("/remote-tree")}) {
                STRATA_OK(work.CreateDirectory(side));
                STRATA_OK(work.CreateDirectory(side + "/sub"));
                STRATA_OK(work.WriteFile(side + "/sub/in", "old"));
                STRATA_OK(work.WriteFile(side + "/sub/anchor", "anchor"));
            }
        }
        const auto rebuild =
            [&](const std::string& fresh, const std::string& moved, const std::string& target) {
                STRATA_OK(work.RemoveFile(fresh + "/sub/in"));
                STRATA_OK(work.RemoveFile(fresh + "/sub/anchor"));
                STRATA_OK(work.RemoveDirectory(fresh + "/sub"));
                STRATA_OK(work.RemoveDirectory(fresh));
                STRATA_OK(work.CreateDirectory(fresh));
                STRATA_OK(work.CreateDirectory(fresh + "/sub"));
                STRATA_OK(work.WriteFile(fresh + "/sub/in", "fresh"));
                STRATA_OK(work.WriteFile(fresh + "/sub/anchor", "anchor"));
                STRATA_OK(work.Rename(moved + "/sub/in", target));
                STRATA_OK(work.WriteFile(target, "changed"));
            };
        if (recreate) {
            for (const auto& side : {std::string("/fresh-left"), std::string("/fresh-right")}) {
                STRATA_OK(work.CreateDirectory(side));
                STRATA_OK(work.WriteFile(side + "/note", "a\nb\nc\n"));
                STRATA_OK(work.WriteFile(side + "/old", "retired"));
            }
        }
        const auto replace = [&](const std::string& fresh, const std::string& edited) {
            if (recreate) {
                STRATA_OK(work.RemoveFile(fresh + "/note"));
                STRATA_OK(work.RemoveFile(fresh + "/old"));
                STRATA_OK(work.RemoveDirectory(fresh));
                STRATA_OK(work.CreateDirectory(fresh));
                STRATA_OK(work.WriteFile(fresh + "/note", "A\nb\nc\n"));
                STRATA_OK(work.WriteFile(edited + "/note", "a\nb\nC\n"));
            }
        };
        STRATA_OK(work.WriteFile("/doc", "start\nanchor\nend"));
        STRATA_OK(work.WriteFile("/clip", std::string_view("x\0z", 3)));
        STRATA_OK(work.CreateDirectory("/draft"));
        STRATA_OK(work.WriteFile("/draft/keep", "a\nb\nc"));
        STRATA_OK(work.WriteFile("/draft/old", "gone"));
        STRATA_OK(work.WriteFile("/shared", "original"));
        STRATA_OK(work.CreateVersion(base));
        STRATA_OK(work.ForkBranch("left"));
        STRATA_OK(work.ForkBranch("right"));
        STRATA_OK(work.CheckoutBranch("left"));
        STRATA_OK(work.WriteFile("/base", "first"));
        STRATA_OK(work.WriteFile("/doc", "left\nanchor\nend"));
        STRATA_OK(work.WriteFile("/clip", std::string_view("a\0z", 3)));
        STRATA_OK(work.Rename("/draft", "/notes"));
        STRATA_OK(work.WriteFile("/notes/keep", "A\nb\nc"));
        STRATA_OK(work.Rename("/shared", "/local"));
        replace("/fresh-left", "/fresh-right");
        if (displaced) {
            rebuild("/local-tree", "/remote-tree", "/saved");
        }
        STRATA_OK(work.CreateVersion(first));
        STRATA_OK(work.CheckoutBranch("right"));
        STRATA_OK(work.WriteFile("/new", "second"));
        STRATA_OK(work.WriteFile("/doc", "start\nanchor\nright"));
        STRATA_OK(work.WriteFile("/clip", std::string_view("x\0b", 3)));
        STRATA_OK(work.WriteFile("/another", "third"));
        STRATA_OK(work.WriteFile("/draft/keep", "a\nb\nC"));
        STRATA_OK(work.RemoveFile("/draft/old"));
        STRATA_OK(work.WriteFile("/draft/add", "added"));
        STRATA_OK(work.Rename("/shared", "/remote"));
        replace("/fresh-right", "/fresh-left");
        if (displaced) {
            rebuild("/remote-tree", "/local-tree", "/outside");
        }
        STRATA_OK(work.WriteFile("/remote", "changed"));
        STRATA_OK(work.CreateVersion(second));
        STRATA_OK(session.Close(work));
    }
    std::mt19937                     random(seed);
    std::vector<std::pair<int, int>> cuts;
    if (sweep) {
        std::puts(
            "trial,event,ordinal,head_before,recovered,second_open,damaged_before,wal_before");
        cuts.emplace_back(-1, 0);
    } else if (count > 48) {
        std::puts("seed,trial,delay_us,flushed,head_before,recovered,second_open,stage");
    }
    for (int i = 0; i < count; ++i) {
        const auto path = root / ("interrupted-" + std::to_string(i));
        STRATA_CHECK(std::filesystem::copy_file(original, path));
        int pipefd[2];
        STRATA_CHECK(pipe(pipefd) == 0);
        if (sweep) {
            std::fflush(stdout);
        }
        const auto child = fork();
        STRATA_CHECK(child >= 0);
        /*
         * The signal is a lower bound on execution progress. The random delay
         * may let the child finish, so only explicit flush receipts force a new head.
         */
        constexpr const char* kStages[]    = {"open", "merge", "flush", "gc", "compact"};
        const auto            stage        = sweep ? -1 : i % 5;
        const bool            acknowledged = sweep ? i == 0 : stage >= 3;
        if (!child) {
            close(pipefd[0]);
            if (sweep) {
                STRATA_CHECK(dup2(pipefd[1], STDOUT_FILENO) == STDOUT_FILENO);
                close(pipefd[1]);
                char point[48];
                std::snprintf(point, sizeof(point), "%d,%d", cuts[i].first, cuts[i].second);
                STRATA_CHECK(setenv("STRATA_RECEIPT_POINT", point, 1) == 0);
                ReceiptInstall(StrataVfs());
            }
            WorkspaceFixture session;
            Workspace        work;
            BranchResult     result;
            const auto       signal = [&](int position) {
                if (position == stage) {
                    STRATA_CHECK(write(pipefd[1], "a", 1) == 1);
                }
            };
            STRATA_OK(session.Open(work, path, options, false));
            signal(0);
            STRATA_CHECK(work.MergeBranch("left", "right", result) == Status::CONFLICT);
            STRATA_CHECK(result.conflict_count_ == (displaced ? 3 : 1));
            STRATA_CHECK(result.conflicts_[0] == "/clip");
            BranchOptions policy{
                .expected_        = first,
                .expected_source_ = second,
                .choices_         = {{"/clip", Resolution::KEEP_BOTH, "/incoming"}}};
            if (displaced) {
                STRATA_CHECK(result.conflicts_[1] == "/remote-tree/sub/in");
                STRATA_CHECK(result.conflicts_[2] == "/saved");
                policy.choices_.push_back({"/remote-tree/sub/in", Resolution::TAKE_SOURCE, {}});
                policy.choices_.push_back({"/saved", Resolution::KEEP_DESTINATION, {}});
            }
            signal(1);
            if (sweep) {
                ReceiptArm();
            }
            STRATA_OK(work.MergeBranch("left", "right", result, policy));
            signal(2);
            STRATA_OK(work.Flush());
            if (sweep) {
                ReceiptReport();
                std::_Exit(0);
            }
            signal(3);
            STRATA_OK(work.TriggerGc());
            STRATA_OK(work.WaitForGc());
            signal(4);
            STRATA_OK(work.Compact());
            for (;;) {
                pause();
            }
        }
        close(pipefd[1]);
        struct pollfd channel{pipefd[0], POLLIN, 0};
        char          ready[256]{};
        const auto    received =
            poll(&channel, 1, 30000) > 0 ? read(pipefd[0], ready, sizeof(ready) - 1) : -1;
        close(pipefd[0]);
        const unsigned delay = sweep ? 0 : random() % (i % 2 ? 4000 : 400);
        if (delay) {
            usleep(delay);
        }
        const bool calibrate = sweep && !i;
        if (!calibrate || received <= 0) {
            STRATA_CHECK(kill(child, SIGKILL) == 0);
        }
        int status = 0;
        STRATA_CHECK(waitpid(child, &status, 0) == child && received > 0);
        if (calibrate) {
            STRATA_CHECK(WIFEXITED(status) && !WEXITSTATUS(status));
            std::array<int, 9> hits{};
            STRATA_CHECK(
                std::sscanf(
                    ready,
                    "trace %d %d %d %d %d %d %d %d",
                    &hits[0],
                    &hits[1],
                    &hits[2],
                    &hits[3],
                    &hits[4],
                    &hits[5],
                    &hits[6],
                    &hits[7]) == 8);
            STRATA_CHECK(hits[2] > 0 && hits[4] > 0);
            hits[8] = hits[2];
            for (unsigned event = 0; event < hits.size(); ++event) {
                for (int ordinal = 1; ordinal <= hits[event]; ++ordinal) {
                    cuts.emplace_back(event, ordinal);
                }
            }
            count = static_cast<int>(cuts.size());
        } else {
            STRATA_CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL);
            if (sweep) {
                int event = -1, ordinal = -1;
                STRATA_CHECK(std::sscanf(ready, "cut %d %d", &event, &ordinal) == 2);
                STRATA_CHECK(event == cuts[i].first && ordinal == cuts[i].second);
            } else {
                STRATA_CHECK(received == 1 && ready[0] == 'a');
            }
        }
        /*
         * Inspect the untouched crash image before automatic open-time recovery.
         * The offline job must agree with both subsequent opens on the snapshot count.
         */
        const auto inspect = [&](Dev::DoctorReport& report) {
            Dev::Doctor doctor;
            STRATA_OK(
                std::getenv("STRATA_TEST_WORKSPACES") ? doctor.StartVolume(path)
                                                      : doctor.Start(path));
            return doctor.Wait(&report);
        };
        Dev::DoctorReport report;
        if (options.metadata_backend_ == MetadataBackend::LOG) {
            const auto assessment = inspect(report);
            STRATA_CHECK(
                assessment == (report.damaged_roots_ ? Status::NEEDS_REPAIR : Status::SUCCESS));
            STRATA_CHECK(!report.repaired_roots_);
        }
        Id restored = 0;
        for (int pass = 0; pass < 2; ++pass) {
            WorkspaceFixture session;
            Workspace        check;
            Branch           left, right;
            STRATA_OK(session.Open(check, path, options, false));
            STRATA_OK(check.GetBranch("left", left));
            STRATA_OK(check.GetBranch("right", right));
            STRATA_CHECK(right.active_ && right.head_ == second);
            STRATA_CHECK(!pass || restored == left.head_);
            restored = left.head_;
            CheckImage(check, base, initial);
            CheckImage(check, first, local);
            CheckImage(check, second, remote);
            std::vector<Snapshot> history;
            STRATA_OK(check.GetVersions(history));
            STRATA_CHECK(history.size() == (restored == first ? 3 : 4));
            STRATA_CHECK(
                options.metadata_backend_ != MetadataBackend::LOG ||
                report.snapshots_ == history.size());
            if (restored == first) {
                STRATA_CHECK(!acknowledged);
            } else {
                STRATA_CHECK(restored > second);
                CheckImage(check, restored, merged);
                Version primary, duplicate;
                STRATA_OK(check.At(restored).Stat("/local", primary));
                STRATA_OK(check.At(restored).Stat("/remote", duplicate));
                STRATA_CHECK(
                    primary.identity_ && duplicate.identity_ &&
                    primary.identity_ != duplicate.identity_);
            }
            STRATA_OK(check.VerifyStorage());
            STRATA_OK(session.Close(check));
        }
        /*
         * A torn sector can leave one redundant descriptor intact. The normal
         * opens above must repair it and seal all recovered transactions.
         */
        if (report.damaged_roots_ || (sweep && options.metadata_backend_ == MetadataBackend::LOG)) {
            Dev::DoctorReport repaired;
            STRATA_OK(inspect(repaired));
            STRATA_CHECK(!repaired.damaged_roots_ && !repaired.wal_transactions_);
            STRATA_CHECK(repaired.snapshots_ == report.snapshots_);
        }
        STRATA_CHECK(std::filesystem::remove(path));
        if (sweep) {
            std::printf(
                "%d,%d,%d,%lld,%lld,1,%llu,%llu\n",
                i,
                cuts[i].first,
                cuts[i].second,
                static_cast<long long>(first),
                static_cast<long long>(restored),
                static_cast<unsigned long long>(report.damaged_roots_),
                static_cast<unsigned long long>(report.wal_transactions_));
        } else if (count > 48) {
            std::printf(
                "%u,%d,%u,%d,%lld,%lld,1,%s\n",
                seed,
                i,
                delay,
                acknowledged,
                static_cast<long long>(first),
                static_cast<long long>(restored),
                kStages[stage]);
            if (i % 50 == 0) {
                std::fflush(stdout);
            }
        }
    }
}
#endif

/**
 * @brief Check every branch transition, including disagreements with a stale caller.
 * @param file New private store.
 * @param options Session settings.
 */
void Exercise(const Path& file, const Options& options) {
    Id           root = 0, first = 0, second = 0, merged = 0;
    Branch       row;
    BranchResult result;
    {
        Workspace workspace;
        STRATA_OK(workspace.Open(file, options));
        STRATA_OK(workspace.WriteFile("/f", "red\nfixed\nblue\n"));
        STRATA_OK(workspace.CreateVersion(root));
        STRATA_OK(workspace.GetBranch("main", row));
        STRATA_CHECK(row.head_ == root && row.active_);
        STRATA_OK(workspace.ForkBranch("work/a"));
        STRATA_OK(workspace.ForkBranch("work/b", "main", root));
        STRATA_CHECK(workspace.ForkBranch("work/a") == Status::ALREADY_EXISTS);
        STRATA_CHECK(workspace.ForkBranch("work/../x") == Status::INVALID_ARGUMENT);
        std::string         cursor;
        std::vector<Branch> page;
        BranchQuery         query{.prefix_ = "work/", .limit_ = 1};
        STRATA_OK(workspace.ListBranches(page, query, &cursor));
        STRATA_CHECK(page.size() == 1 && page[0].name_ == "work/a" && cursor == "work/a");
        query.cursor_ = cursor;
        STRATA_OK(workspace.ListBranches(page, query, &cursor));
        STRATA_CHECK(page.size() == 1 && page[0].name_ == "work/b" && cursor.empty());
        STRATA_OK(workspace.ListBranches(page, {.exclude_prefix_ = "work/"}));
        STRATA_CHECK(page.size() == 1 && page[0].name_ == "main");
        STRATA_OK(workspace.CheckoutBranch("work/a"));
        STRATA_OK(workspace.WriteFile("/f", "orange\nfixed\nblue\n"));
        STRATA_CHECK(workspace.CheckoutBranch("work/b") == Status::BUSY);
        STRATA_OK(workspace.WriteFile("/a", "left"));
        STRATA_OK(workspace.CreateVersion(first));
        STRATA_OK(workspace.CheckoutBranch("work/b"));
        STRATA_OK(workspace.WriteFile("/f", "red\nfixed\ngreen\n"));
        STRATA_OK(workspace.WriteFile("/b", "right"));
        STRATA_OK(workspace.CreateVersion(second));
        STRATA_CHECK(workspace.ForkBranch("bad", "work/b", first) == Status::NOT_FOUND);
        STRATA_CHECK(workspace.RemoveBranch("work/b") == Status::BUSY);
        STRATA_CHECK(workspace.MergeBranch("main", "work/b", result) == Status::INVALID_ARGUMENT);
        STRATA_CHECK(
            workspace.MergeBranch("work/a", "work/b", result, {.expected_ = root}) ==
                Status::CONFLICT &&
            result.head_ == first);
        STRATA_OK(workspace.MergeBranch(
            "work/a",
            "work/b",
            result,
            {.expected_ = first, .into_ = "joint", .message_ = "independent edits"}));
        merged = result.head_;
        STRATA_CHECK(merged > second && result.base_ == root && !result.fast_forward_);
        Expect(workspace, merged, "/f", "orange\nfixed\ngreen\n");
        Expect(workspace, merged, "/a", "left");
        Expect(workspace, merged, "/b", "right");
        Expect(workspace, first, "/f", "orange\nfixed\nblue\n");
        Expect(workspace, second, "/f", "red\nfixed\ngreen\n");
        STRATA_OK(workspace.GetBranch("work/b", row));
        STRATA_CHECK(row.head_ == second && row.active_);
        STRATA_OK(workspace.PublishBranch("work/a", result));
        STRATA_CHECK(workspace.PublishBranch("work/b", result) == Status::CONFLICT);
        STRATA_CHECK(
            workspace.PublishBranch("joint", result, {.expected_ = root}) == Status::CONFLICT);
        STRATA_CHECK(
            workspace.PublishBranch("joint", result, {.expected_ = first}) == Status::CONFLICT);
        STRATA_OK(workspace.PublishBranch("joint", result, {.expected_ = first, .force_ = true}));
        STRATA_CHECK(result.head_ == merged);
        STRATA_OK(workspace.PublishBranch("joint", result));
        STRATA_CHECK(result.unchanged_);
        STRATA_OK(workspace.CheckoutBranch("main"));
        STRATA_OK(workspace.Flush());
        STRATA_OK(workspace.Shutdown());
    }
    {
        Workspace workspace;
        STRATA_OK(workspace.Open(file, options));
        STRATA_OK(workspace.GetBranch("main", row));
        STRATA_CHECK(row.head_ == merged && row.active_);
        STRATA_OK(workspace.MergeBranch("joint", "work/a", result));
        STRATA_CHECK(result.unchanged_ && result.head_ == merged);
        STRATA_OK(workspace.MergeBranch("joint", "work/b", result));
        STRATA_CHECK(result.unchanged_);
        STRATA_CHECK(workspace.RemoveBranch("work/a", merged) == Status::CONFLICT);
        STRATA_OK(workspace.RemoveBranch("work/a", first));
        STRATA_CHECK(workspace.ForkBranch("work/a") == Status::ALREADY_EXISTS);
        STRATA_CHECK(workspace.SetRetention(1) == Status::BUSY);
        STRATA_OK(workspace.SetRetention(2));
        STRATA_OK(workspace.Compact());
        STRATA_OK(workspace.ForkBranch("work/a"));
        Expect(workspace, second, "/f", "red\nfixed\ngreen\n");
        Expect(workspace, merged, "/f", "orange\nfixed\ngreen\n");
        STRATA_OK(workspace.RemoveBranch("work/b"));
        STRATA_OK(workspace.SetRetention(1));
        STRATA_OK(workspace.Compact());
        STRATA_OK(workspace.VerifyStorage());
        STRATA_OK(workspace.Shutdown());
    }
    Workspace final;
    STRATA_OK(final.Open(file, options));
    Expect(final, merged, "/a", "left");
    Expect(final, merged, "/b", "right");
    STRATA_OK(final.Shutdown());
}

/**
 * @brief Ensure a failed merge cannot publish a clean subset and concurrent updates are
 * conditional.
 * @param file New private volume.
 */
void Conflicts(const Path& file) {
    Workspace    workspace;
    BranchResult result;
    Branch       row;
    Id           first = 0, second = 0;
    STRATA_OK(workspace.Open(file, TestOptions()));
    STRATA_OK(workspace.ForkBranch("left"));
    STRATA_OK(workspace.ForkBranch("right"));
    STRATA_OK(workspace.CheckoutBranch("left"));
    STRATA_OK(workspace.WriteFile("/same", "left"));
    STRATA_OK(workspace.CreateVersion(first));
    STRATA_OK(workspace.CheckoutBranch("right"));
    STRATA_OK(workspace.WriteFile("/same", "right"));
    STRATA_OK(workspace.WriteFile("/only", "other"));
    STRATA_OK(workspace.CreateVersion(second));
    STRATA_CHECK(workspace.MergeBranch("left", "right", result) == Status::CONFLICT);
    STRATA_CHECK(result.conflict_count_ == 1 && result.conflicts_.front() == "/same");
    STRATA_OK(workspace.GetBranch("left", row));
    STRATA_CHECK(row.head_ == first);
    Version absent;
    STRATA_CHECK(workspace.At(first).Stat("/only", absent) == Status::NOT_FOUND);
    STRATA_OK(workspace.GetBranch("main", row));
    std::array<Status, 2> status{};
    auto                  publish = [&](int i) {
        BranchResult local;
        status[i] = workspace.PublishBranch(i ? "right" : "left", local, {.expected_ = row.head_});
    };
    std::thread a(publish, 0), b(publish, 1);
    a.join();
    b.join();
    STRATA_CHECK(
        (status[0] == Status::SUCCESS && status[1] == Status::CONFLICT) ||
        (status[1] == Status::SUCCESS && status[0] == Status::CONFLICT));
    STRATA_OK(workspace.MergeBranch("left", "right", result, {.units_ = {{"/same"}}}));
    STRATA_CHECK(result.overwritten_count_ == 1);
    Expect(workspace, result.head_, "/same", "right");
    Expect(workspace, result.head_, "/only", "other");
    STRATA_OK(workspace.Rollback(first));
    STRATA_OK(workspace.WriteFile("/detached", "safe"));
    Id detached = 0;
    STRATA_OK(workspace.CreateVersion(detached));
    STRATA_OK(workspace.GetBranch("right", row));
    STRATA_CHECK(!row.active_ && row.head_ == second);
    STRATA_OK(workspace.Shutdown());
}

}

/**
 * @brief Exercise only public API calls in disposable private volumes.
 * @param argc Argument count.
 * @param argv Optional compare argument selects the timed workload.
 * @return Zero after all retained images and conditional writes pass.
 */
int main(int argc, char** argv) {
    const auto root = std::filesystem::temp_directory_path() /
                      ("strata-branches-" + std::to_string(std::random_device{}()));
    STRATA_CHECK(std::filesystem::create_directory(root));
#ifdef STRATA_TEST_FORK
    if (argc == 2 && std::string_view(argv[1]) == "boundaries") {
        Interrupted(root, 1, 1516, true);
        STRATA_CHECK(std::filesystem::remove_all(root) > 0);
        return 0;
    }
    if (argc == 4 && std::string_view(argv[1]) == "interrupt") {
        const int count = std::atoi(argv[2]);
        STRATA_CHECK(count > 0 && count <= 100000);
        Interrupted(root, count, static_cast<unsigned>(std::strtoul(argv[3], nullptr, 10)));
        STRATA_CHECK(std::filesystem::remove_all(root) > 0);
        return 0;
    }
#endif
    if (argc == 2 && std::string_view(argv[1]) == "compare") {
        Measure(root / "speed");
        STRATA_CHECK(std::filesystem::remove_all(root) > 0);
        return 0;
    }
    Reconcile();
    MoveAndEdit(root / "move");
    RecreatedDirectory(root / "rebuilt");
    DisplacedMove(root / "displaced");
    RemovedParent(root / "parent");
    ResolveMoved(root / "choices");
    CountConflicts(root / "conflict-count");
    Descendants(root / "descendants");
    Media(root / "media");
    Exercise(root / "ordinary", TestOptions());
    auto options = TestOptions();
    if (options.metadata_backend_ == MetadataBackend::LOG) {
        options.log_wal_ = true;
        Exercise(root / "wal", options);
    }
    Conflicts(root / "conflict");
#ifdef STRATA_TEST_FORK
    Interrupted(root);
#endif
    STRATA_CHECK(std::filesystem::remove_all(root) > 0);
    return 0;
}
