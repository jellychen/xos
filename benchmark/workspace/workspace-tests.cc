/**
 * @file workspace-tests.cc
 * @brief Verifies workspace behavior using isolated directories and outside sentinel files.
 */

#include "check.h"
#include "../../components/workspace/workspace.h"
#include "../../common/files/temporary-directory.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <string_view>
#ifndef COMMON_PORTABLE
#include <thread>
#endif

#if defined(__APPLE__) || defined(__linux__)
#include <sys/stat.h>
#elif defined(_WIN32)
#include <windows.h>
#endif

namespace {

/**
 * @brief Native paths, workspace operations and the write policies under test.
 */
namespace Fs = std::filesystem;
using XOS::Workspace;
using Mode = Workspace::WriteMode;

/**
 * @brief Check binding, conversion and isolation between independently configured roots.
 * @param base Private test directory.
 * @throws std::exception If setup or a check fails.
 */
void CheckBinding(const Fs::path& base) {
    /*
     * Rejected initial roots must not default to the process working directory.
     */
    Workspace  space;
    const auto previous = Fs::current_path();
    WORKSPACE_CHECK(!space.HasRoot());
    WORKSPACE_CHECK(!space.ReadFile("missing"));
    WORKSPACE_CHECK(!space.WriteText("missing", "data"));
    WORKSPACE_CHECK(!space.SetRoot(""));
    WORKSPACE_CHECK(!space.SetRoot(base / "project", false));
    WORKSPACE_CHECK(!Fs::exists(base / "project"));
    WORKSPACE_CHECK(space.SetRoot(base / "project"));
    WORKSPACE_CHECK(space.HasRoot());
    WORKSPACE_CHECK(space.GetRoot() == Fs::canonical(base / "project"));
    WORKSPACE_CHECK(space.GetAbsolutePath().GetValue() == space.GetRoot());
    WORKSPACE_CHECK(space.GetRelativePath(space.GetRoot()).GetValue() == ".");
    WORKSPACE_CHECK(space.GetSpace());
    WORKSPACE_CHECK(space.IsDirectory(".").GetValue());
    WORKSPACE_CHECK(space.IsEmpty(".").GetValue());

    /*
     * Resolution alone cannot create parents. A prefix shared with a sibling is insufficient.
     */
    const auto future = space.GetAbsolutePath("./docs//./future.txt");
    WORKSPACE_CHECK(future && future.GetValue() == space.GetRoot() / "docs/future.txt");
    WORKSPACE_CHECK(space.GetRelativePath(future.GetValue()).GetValue() == "docs/future.txt");
    WORKSPACE_CHECK(!space.GetRelativePath("relative"));
    WORKSPACE_CHECK(!space.GetRelativePath(space.GetRoot().parent_path() / "project-other/file"));
    WORKSPACE_CHECK(!space.Exists("docs").GetValue());
    WORKSPACE_CHECK(!space.OpenFile("docs/missing"));
    WORKSPACE_CHECK(!space.Exists("docs").GetValue());

    /*
     * Failed rebinding preserves the old root. Copies and open handles have independent lives.
     */
    WORKSPACE_CHECK(space.WriteText("name", "first"));
    WORKSPACE_CHECK(!space.SetRoot(space.GetRoot() / "name"));
    const auto copy = space;
    auto       file = space.OpenFile("name");
    WORKSPACE_CHECK(file);
    WORKSPACE_CHECK(space.SetRoot(base / "second"));
    WORKSPACE_CHECK(space.WriteText("name", "second"));
    WORKSPACE_CHECK(copy.ReadText("name").GetValue() == "first");
    WORKSPACE_CHECK(space.ReadText("name").GetValue() == "second");
    space.Reset();
    WORKSPACE_CHECK(!space.HasRoot() && space.GetRoot().empty());
    WORKSPACE_CHECK(!space.GetAbsolutePath());
    WORKSPACE_CHECK(file.GetValue().GetLength().GetValue() == 5);
    WORKSPACE_CHECK(!file.GetValue().Close());
    WORKSPACE_CHECK(space.SetRoot(copy.GetRoot(), false));
    WORKSPACE_CHECK(space.ReadText("name").GetValue() == "first");
    WORKSPACE_CHECK(Fs::current_path() == previous);
}

/**
 * @brief Exercise byte limits, lossless text, publication modes and random access.
 * @param base Private test directory.
 * @throws std::exception If setup or a check fails.
 */
void CheckFiles(const Fs::path& base) {
    /*
     * Text includes a zero byte and a native-independent line ending.
     */
    Workspace                  space;
    const Fs::path             name(u8"记录/当天 内容.txt");
    constexpr std::string_view kText("a\0b\r\n", 5);
    WORKSPACE_CHECK(space.SetRoot(base / "files"));
    WORKSPACE_CHECK(space.WriteText(name, kText, Mode::CREATE_EXCLUSIVE));
    WORKSPACE_CHECK(!space.WriteText(name, "lost", Mode::CREATE_EXCLUSIVE));
    WORKSPACE_CHECK(space.IsFile(name).GetValue());
    WORKSPACE_CHECK(!space.IsDirectory(name).GetValue());
    WORKSPACE_CHECK(space.GetLastWriteTime(name));
    WORKSPACE_CHECK(space.GetFileSize(name).GetValue() == kText.size());
    WORKSPACE_CHECK(space.ReadText(name, kText.size()).GetValue() == kText);
    WORKSPACE_CHECK(space.ReadText(name, 4).GetError() == std::errc::file_too_large);
    WORKSPACE_CHECK(space.WriteText(name, "tail", Mode::APPEND));
    WORKSPACE_CHECK(space.ReadText(name).GetValue() == std::string(kText) + "tail");

    /*
     * A published replacement leaves the previous file visible to its existing reader.
     */
    auto original = space.OpenFile(name);
    WORKSPACE_CHECK(original);
    WORKSPACE_CHECK(space.WriteText(name, "x"));
    WORKSPACE_CHECK(original.GetValue().GetLength().GetValue() == kText.size() + 4);
    std::array<std::uint8_t, kText.size() + 4> before{};
    WORKSPACE_CHECK(original.GetValue().ReadAtBestEffort(0, before).IsComplete(before.size()));
    WORKSPACE_CHECK(std::string(before.begin(), before.end()) == std::string(kText) + "tail");
    WORKSPACE_CHECK(!original.GetValue().Close());
    WORKSPACE_CHECK(space.ReadText(name).GetValue() == "x");
    WORKSPACE_CHECK(space.WriteText(name, {}));
    WORKSPACE_CHECK(space.ReadText(name, 0).GetValue().empty());
    WORKSPACE_CHECK(space.IsEmpty(name).GetValue());

    /*
     * Appending to a missing name creates parents. Preserve high bits and zero bytes.
     */
    const Workspace::Bytes bytes{0, 1, 128, 255};
    WORKSPACE_CHECK(space.WriteFile("data/raw", bytes, Mode::APPEND));
    WORKSPACE_CHECK(space.ReadFile("data/raw", 4).GetValue() == bytes);
    WORKSPACE_CHECK(space.ReadFile("data/raw", 0).GetError() == std::errc::file_too_large);
    WORKSPACE_CHECK(space.WriteFile("data/raw", bytes, Mode::APPEND));
    WORKSPACE_CHECK(space.GetFileSize("data/raw").GetValue() == 8);
    WORKSPACE_CHECK(!space.ResizeFile("data/raw", -1));
    WORKSPACE_CHECK(space.ResizeFile("data/raw", 4));
    WORKSPACE_CHECK(space.ReadFile("data/raw").GetValue() == bytes);
    WORKSPACE_CHECK(space.ResizeFile("data/raw", 8));

    /*
     * Positioned transfers reuse the same owner and only change the requested range.
     */
    auto opened = space.OpenFile("data/raw", {XOS::Common::FileAccess::READ_WRITE});
    WORKSPACE_CHECK(opened);
    std::array<std::uint8_t, 4> tail{};
    WORKSPACE_CHECK(opened.GetValue().WriteAtBestEffort(4, bytes).IsComplete(4));
    WORKSPACE_CHECK(opened.GetValue().ReadAtBestEffort(4, tail).IsComplete(4));
    WORKSPACE_CHECK(std::equal(bytes.begin(), bytes.end(), tail.begin()));
    WORKSPACE_CHECK(!opened.GetValue().Close());
    WORKSPACE_CHECK(space.WriteFile("data/raw", {}));
    WORKSPACE_CHECK(space.ReadFile("data/raw", 0).GetValue().empty());
    WORKSPACE_CHECK(!space.WriteFile("data", bytes));
    WORKSPACE_CHECK(!space.WriteText("new/", "x"));
    WORKSPACE_CHECK(!space.ReadText("data"));
    WORKSPACE_CHECK(!space.CreateDirectories("data/raw/child"));
    WORKSPACE_CHECK(!space.WriteText("data/raw/child", "x"));

    /*
     * Invalid policies and empty filenames cannot create files or implicit parents.
     */
    WORKSPACE_CHECK(space.ReadText("").GetError() == std::errc::invalid_argument);
    WORKSPACE_CHECK(!space.WriteText("invalid/new", "x", static_cast<Mode>(-1)));
    WORKSPACE_CHECK(!space.Exists("invalid").GetValue());
    WORKSPACE_CHECK(!space.Exists("new").GetValue());
}

/**
 * @brief Verify same-parent directory renames and both directory deletion policies.
 * @param base Private test directory.
 * @throws std::exception If setup or a check fails.
 */
void CheckDirectories(const Fs::path& base) {
    /*
     * Preserve the original parent and the full subtree across a rename.
     */
    Workspace space;
    WORKSPACE_CHECK(space.SetRoot(base / "directories"));
    WORKSPACE_CHECK(space.CreateDirectories("docs/draft/child"));
    WORKSPACE_CHECK(space.CreateDirectories("docs/taken"));
    WORKSPACE_CHECK(space.WriteText("docs/draft/child/note", "keep"));
    WORKSPACE_CHECK(!space.RenameDirectory("docs/draft", "taken"));
    WORKSPACE_CHECK(!space.RenameDirectory("docs/draft", "../other"));
    WORKSPACE_CHECK(!space.RenameDirectory("docs/draft", "taken/new"));
    WORKSPACE_CHECK(!space.RenameDirectory(".", "other"));
    WORKSPACE_CHECK(space.RenameDirectory("docs/draft/.", "final"));
    WORKSPACE_CHECK(!space.Exists("docs/draft").GetValue());
    WORKSPACE_CHECK(space.ReadText("docs/final/child/note").GetValue() == "keep");

    /*
     * A subdirectory alone prevents deletion, as does a single ordinary file.
     */
    WORKSPACE_CHECK(!space.DeleteDirectory("docs/final"));
    WORKSPACE_CHECK(!space.DeleteDirectory("docs/final/child", false));
    WORKSPACE_CHECK(!space.DeleteDirectory("docs/final/child/note", true));
    WORKSPACE_CHECK(!space.RenameDirectory("docs/final/child/note", "file"));
    WORKSPACE_CHECK(!space.DeleteDirectory(".", true));
    WORKSPACE_CHECK(!space.DeleteDirectory("../directories", true));
    WORKSPACE_CHECK(space.ReadText("docs/final/child/note").GetValue() == "keep");

    /*
     * Recursive deletion counts the whole subtree and leaves sibling directories intact.
     */
    WORKSPACE_CHECK(space.DeleteDirectory("docs/final", true).GetValue() == 3);
    WORKSPACE_CHECK(!space.Exists("docs/final").GetValue());
    WORKSPACE_CHECK(space.DeleteDirectory("docs/final", true).GetValue() == 0);
    WORKSPACE_CHECK(space.DeleteDirectory("docs/taken", false).GetValue() == 1);
    WORKSPACE_CHECK(space.DeleteDirectory("docs").GetValue() == 1);
    WORKSPACE_CHECK(!space.DeleteDirectory("."));
}

/**
 * @brief Check deterministic listing, collision policies and deletion counts.
 * @param base Private test directory.
 * @throws std::exception If setup or a check fails.
 */
void CheckTree(const Fs::path& base) {
    /*
     * Direct children and descendant paths are always relative to the workspace.
     */
    Workspace space;
    WORKSPACE_CHECK(space.SetRoot(base / "tree"));
    WORKSPACE_CHECK(space.CreateDirectories("src/z/empty"));
    WORKSPACE_CHECK(space.CreateDirectories("src/z/empty"));
    WORKSPACE_CHECK(space.WriteText("src/a", "data"));
    WORKSPACE_CHECK(space.WriteText("src/.hidden", "kept"));
    WORKSPACE_CHECK(space.List().GetValue().size() == 1);
    WORKSPACE_CHECK(space.List("src").GetValue().size() == 3);
    const auto entries = space.List("src", true);
    WORKSPACE_CHECK(entries && entries.GetValue().size() == 4);
    WORKSPACE_CHECK(entries.GetValue()[0].path_ == "src/.hidden");
    WORKSPACE_CHECK(entries.GetValue()[1].path_ == "src/a");
    WORKSPACE_CHECK(entries.GetValue()[1].type_ == Fs::file_type::regular);
    WORKSPACE_CHECK(entries.GetValue()[2].type_ == Fs::file_type::directory);
    WORKSPACE_CHECK(entries.GetValue()[3].path_ == "src/z/empty");
    WORKSPACE_CHECK(!space.List("src/a"));
    WORKSPACE_CHECK(!space.List("missing"));

    /*
     * Both copy and rename must preserve an occupied destination.
     */
    WORKSPACE_CHECK(!space.CopyFileTo("missing", "unused/copy"));
    WORKSPACE_CHECK(!space.Exists("unused").GetValue());
    WORKSPACE_CHECK(space.CopyFileTo("src/a", "dest/b"));
    WORKSPACE_CHECK(!space.CopyFileTo("src/.hidden", "dest/b"));
    WORKSPACE_CHECK(!space.Move("src/.hidden", "dest/b"));
    WORKSPACE_CHECK(space.ReadText("dest/b").GetValue() == "data");
    WORKSPACE_CHECK(space.Move("dest/b", "dest/c"));
    WORKSPACE_CHECK(!space.Exists("dest/b").GetValue());
    WORKSPACE_CHECK(space.Move("src", "dest/src"));
    WORKSPACE_CHECK(space.ReadText("dest/src/.hidden").GetValue() == "kept");
    WORKSPACE_CHECK(!space.Remove("dest"));
    WORKSPACE_CHECK(space.Remove("dest/c").GetValue());
    WORKSPACE_CHECK(!space.Remove("dest/c").GetValue());
    WORKSPACE_CHECK(space.RemoveAll("dest").GetValue() == 6);
    WORKSPACE_CHECK(space.RemoveAll("dest").GetValue() == 0);
    WORKSPACE_CHECK(space.IsEmpty(".").GetValue());
}

/**
 * @brief Verify distinct roots, shared storage and subdirectory lifetimes.
 * @param base Private test directory.
 * @throws std::exception If setup or a check fails.
 */
void CheckInstances(const Fs::path& base) {
    /*
     * The same relative name must always use the receiving instance's binding.
     */
    auto first  = Workspace::Open(base / "one").GetValue();
    auto second = Workspace::Open(base / "two").GetValue();
    auto shared = Workspace::Open(first.GetRoot(), false).GetValue();
    WORKSPACE_CHECK(!first.OpenSubdirectory("missing"));
    auto child = first.OpenSubdirectory("assets", true).GetValue();
    WORKSPACE_CHECK(child.WriteText("model", "first"));
    WORKSPACE_CHECK(second.WriteText("assets/model", "second"));
    WORKSPACE_CHECK(shared.ReadText("assets/model").GetValue() == "first");
    WORKSPACE_CHECK(!child.GetRelativePath(first.GetRoot()));
    WORKSPACE_CHECK(!child.WriteText("../outside", "escape"));
    WORKSPACE_CHECK(!first.OpenSubdirectory("assets/model"));
    WORKSPACE_CHECK(!first.OpenSubdirectory("../two", true));
    WORKSPACE_CHECK(!first.IsInsideWorkspace(second.GetRoot()));
    WORKSPACE_CHECK(first.IsInsideWorkspace(child.GetRoot()));
    WORKSPACE_CHECK(!child.DeleteDirectory(".", true));

#ifndef COMMON_PORTABLE
    /*
     * Concurrent exclusive creation through distinct instances has only one winner.
     * The unrelated root can use the same filename without colliding.
     */
    bool        created = false;
    std::thread worker([&] { created = static_cast<bool>(shared.CreateEmptyFile("claim")); });
    const bool  claimed = static_cast<bool>(first.CreateEmptyFile("claim"));
    worker.join();
    WORKSPACE_CHECK(created != claimed);
    WORKSPACE_CHECK(second.CreateEmptyFile("claim"));
#endif

    /*
     * Resetting or rebinding either parent cannot redirect an existing child.
     */
    auto file = shared.OpenFile("assets/model");
    WORKSPACE_CHECK(file);
    shared.Reset();
    WORKSPACE_CHECK(first.SetRoot(second.GetRoot(), false));
    WORKSPACE_CHECK(first.ReadText("assets/model").GetValue() == "second");
    WORKSPACE_CHECK(child.ReadText("model").GetValue() == "first");
    WORKSPACE_CHECK(file.GetValue().GetLength().GetValue() == 5);
    WORKSPACE_CHECK(!file.GetValue().Close());
}

/**
 * @brief Validate path decomposition, metadata, directory aggregates and search pruning.
 * @param base Private test directory.
 * @throws std::exception If setup or a check fails.
 */
void CheckInspection(const Fs::path& base) {
    /*
     * Keep every reported path usable with its originating workspace.
     */
    auto space = Workspace::Open(base / "inspect").GetValue();
    WORKSPACE_CHECK(space.JoinPath("docs", "./file.txt").GetValue() == "docs/file.txt");
    WORKSPACE_CHECK(!space.JoinPath("docs", base));
    WORKSPACE_CHECK(space.NormalizePath("./docs//./a").GetValue() == "docs/a");
    WORKSPACE_CHECK(!space.IsValidPath("../outside"));
    WORKSPACE_CHECK(space.IsValidPath("docs/future"));
    WORKSPACE_CHECK(space.GetFileName("docs/a.b.c").GetValue() == "a.b.c");
    WORKSPACE_CHECK(space.GetFileStem("docs/a.b.c").GetValue() == "a.b");
    WORKSPACE_CHECK(space.GetExtension("docs/a.b.c").GetValue() == ".c");
    WORKSPACE_CHECK(space.ReplaceExtension("docs/a.b.c", "txt").GetValue() == "docs/a.b.txt");
    WORKSPACE_CHECK(!space.ReplaceExtension("docs/a", "../bad"));
    WORKSPACE_CHECK(space.GetParentPath("file.txt").GetValue() == ".");
    WORKSPACE_CHECK(space.GetParentPath(".").GetValue().empty());
    WORKSPACE_CHECK(space.GetPathDepth("docs/file.txt").GetValue() == 2);
    WORKSPACE_CHECK(space.GetPathDepth(".").GetValue() == 0);
    WORKSPACE_CHECK(space.IsSubpath("docs", "docs/a").GetValue());
    WORKSPACE_CHECK(!space.IsSubpath("doc", "docs/a").GetValue());
    WORKSPACE_CHECK(!space.IsSubpath("docs", "docs").GetValue());

    /*
     * Include hidden descendants, mixed case extensions and an empty directory.
     */
    WORKSPACE_CHECK(space.WriteText("docs/one.txt", "a"));
    WORKSPACE_CHECK(space.WriteText("docs/two.TXT", "bbb"));
    WORKSPACE_CHECK(space.WriteText("docs/more/three.txt", "cc"));
    WORKSPACE_CHECK(space.WriteText("docs/.private/four.txt", "dddd"));
    WORKSPACE_CHECK(space.CreateSingleDirectory("docs/empty"));
    WORKSPACE_CHECK(!space.CreateSingleDirectory("docs/empty"));
    WORKSPACE_CHECK(!space.CreateSingleDirectory("absent/child"));
    WORKSPACE_CHECK(space.IsSameFile("docs/one.txt", "docs/./one.txt").GetValue());
    WORKSPACE_CHECK(space.IsDirectoryEmpty("docs/empty").GetValue());
    WORKSPACE_CHECK(space.HasChildren("docs").GetValue());
    WORKSPACE_CHECK(space.GetChildCount("docs").GetValue() == 5);
    WORKSPACE_CHECK(space.ListDirectories("docs").GetValue().size() == 3);
    WORKSPACE_CHECK(space.ListFiles("docs", true).GetValue().size() == 4);
    WORKSPACE_CHECK(space.GetDirectorySize("docs", false).GetValue() == 4);
    const auto info = space.GetFileInfo("docs/one.txt").GetValue();
    WORKSPACE_CHECK(info.name_ == "one.txt" && info.stem_ == "one" && info.extension_ == ".txt");
    WORKSPACE_CHECK(info.absolute_path_ == space.GetRoot() / info.relative_path_);
    WORKSPACE_CHECK(info.parent_path_ == "docs" && info.size_ == 1 && info.link_count_ == 1);
    WORKSPACE_CHECK(!space.GetDirectoryInfo("docs/one.txt"));
    WORKSPACE_CHECK(!space.GetFileInfo("absent"));
    WORKSPACE_CHECK(!space.SetPermissions(".", Fs::perms::none));
    WORKSPACE_CHECK(space.SetPermissions("docs/one.txt", Fs::perms::owner_read));
    WORKSPACE_CHECK(space.GetFileInfo("docs/one.txt").GetValue().read_only_);
    WORKSPACE_CHECK(space.SetPermissions("docs/one.txt", info.permissions_));

    /*
     * Aggregates exclude the requested directory. Tree paths retain their prefix.
     */
    const auto stats = space.GetDirectoryStats("docs").GetValue();
    WORKSPACE_CHECK(
        stats.file_count_ == 4 && stats.directory_count_ == 3 && stats.total_size_ == 10);
    WORKSPACE_CHECK(
        stats.hidden_count_ == 1 && stats.empty_directory_count_ == 1 && stats.max_depth_ == 2);
    WORKSPACE_CHECK(stats.largest_file_ == "docs/.private/four.txt" && stats.latest_modified_time_);
    const auto tree = space.GetDirectoryTree("docs").GetValue();
    WORKSPACE_CHECK(tree.children_.size() == 5);
    WORKSPACE_CHECK(tree.children_.front().children_.front().path_ == "docs/.private/four.txt");
    WORKSPACE_CHECK(space.GetDirectoryTree().GetValue().children_.size() == 1);

    /*
     * Apply size, visibility and depth constraints before sorting and pagination.
     */
    Workspace::SearchOptions options;
    options.recursive_      = true;
    options.include_hidden_ = false;
    options.extensions_     = {".txt"};
    options.case_sensitive_ = false;
    options.pattern_        = "*?.t*t";
    options.sort_by_        = Workspace::SortBy::SIZE;
    options.descending_     = true;
    options.min_size_       = 1;
    options.max_size_       = 3;
    const auto matches      = space.Search("docs", options).GetValue();
    WORKSPACE_CHECK(matches.size() == 3 && matches[0].name_ == "two.TXT");
    WORKSPACE_CHECK(space.FindFirst("docs", options).GetValue()->size_ == 3);
    options.offset_ = 1;
    options.limit_  = 1;
    WORKSPACE_CHECK(space.Search("docs", options).GetValue().front().name_ == "three.txt");
    options.max_depth_ = 1;
    WORKSPACE_CHECK(space.Search("docs", options).GetValue().front().name_ == "one.txt");
    options.offset_ = 100;
    WORKSPACE_CHECK(!space.FindFirst("docs", options).GetValue());
    options.min_size_ = 5;
    WORKSPACE_CHECK(!space.Search("docs", options));
    WORKSPACE_CHECK(space.FindByExtension("docs", ".txt", true).GetValue().size() == 3);
    WORKSPACE_CHECK(space.FindByName("docs", "t?o.*").GetValue().size() == 1);
    WORKSPACE_CHECK(space.RemoveEmptyDirectories().GetValue() == 1);
    WORKSPACE_CHECK(!space.ClearDirectory("."));
    WORKSPACE_CHECK(space.ClearDirectory("docs").GetValue() == 6);
    WORKSPACE_CHECK(space.IsDirectoryEmpty("docs").GetValue());
}

/**
 * @brief Verify byte ranges, lines across chunk boundaries, CRC32C and temporary lifetimes.
 * @param base Private test directory.
 * @throws std::exception If setup or a check fails.
 */
void CheckStreams(const Fs::path& base) {
    /*
     * Validate an established CRC32C test vector and preserve unaffected range bytes.
     */
    auto space = Workspace::Open(base / "streams").GetValue();
    WORKSPACE_CHECK(space.Touch("source"));
    WORKSPACE_CHECK(space.AppendText("source", "123456789"));
    WORKSPACE_CHECK(space.Touch("source"));
    WORKSPACE_CHECK(space.VerifyChecksum("source", 0xe3069283U).GetValue());
    WORKSPACE_CHECK(!space.VerifyChecksum("source", 0).GetValue());
    WORKSPACE_CHECK(space.CopyFileTo("source", "copy"));
    WORKSPACE_CHECK(space.CompareFiles("source", "copy").GetValue());
    const Workspace::Bytes patch{0, 255};
    WORKSPACE_CHECK(space.WriteRange("copy", 7, patch));
    WORKSPACE_CHECK(space.ReadRange("copy", 7, 500).GetValue() == patch);
    WORKSPACE_CHECK(space.ReadRange("copy", 100, 50).GetValue().empty());
    WORKSPACE_CHECK(!space.ReadRange("copy", -1, 1));
    WORKSPACE_CHECK(space.AppendFile("copy", patch));
    WORKSPACE_CHECK(!space.CompareFiles("source", "copy").GetValue());
    WORKSPACE_CHECK(space.ClearFile("copy"));
    WORKSPACE_CHECK(space.IsEmpty("copy").GetValue());
    WORKSPACE_CHECK(space.RenameFile("copy", "empty"));
    WORKSPACE_CHECK(space.DeleteRegularFile("empty").GetValue());
    WORKSPACE_CHECK(!space.DeleteRegularFile("."));

    /*
     * The pattern and CRLF pair each straddle the default reader boundary.
     */
    const std::string prefix(65535, 'a');
    WORKSPACE_CHECK(space.WriteText("lines", prefix + "\r\n\nlast"));
    WORKSPACE_CHECK(space.ReadFirstLines("lines", 1).GetValue().front() == prefix);
    WORKSPACE_CHECK(space.ReadLastLines("lines", 2).GetValue().front().empty());
    WORKSPACE_CHECK(space.ReadLastLines("lines", 1).GetValue().front() == "last");
    WORKSPACE_CHECK(space.ReadLastLines("lines", 0).GetValue().empty());
    WORKSPACE_CHECK(space.SearchText(".", "a\r\n\n").GetValue().size() == 1);
    const std::vector<std::string> lines{"one", "", "three"};
    WORKSPACE_CHECK(space.WriteLines("lines", lines));
    WORKSPACE_CHECK(space.ReadLines("lines").GetValue() == lines);
    std::size_t seen    = 0;
    const auto  stopped = space.ReadChunks(
        "source",
        [&seen](auto bytes) {
            seen += bytes.size();
            return false;
        },
        3);
    WORKSPACE_CHECK(!stopped && stopped.GetError() == std::errc::operation_canceled && seen == 3);
    WORKSPACE_CHECK(!space.ReadChunks("source", {}));

    /*
     * Owners remove private entries even when the original workspace is reset.
     */
    WORKSPACE_CHECK(space.CreateDirectories("tmp"));
    const auto retained = space;
    {
        auto temporary = space.CreateTemporaryDirectory("tmp");
        auto file      = space.CreateTemporaryFile("tmp");
        WORKSPACE_CHECK(temporary && file);
        WORKSPACE_CHECK(space.IsInsideWorkspace(file.GetValue().Path()));
        WORKSPACE_CHECK(space.IsInsideWorkspace(temporary.GetValue().Path()));
        WORKSPACE_CHECK(space.GetChildCount("tmp").GetValue() == 2);
        space.Reset();
    }
    WORKSPACE_CHECK(retained.IsEmpty("tmp").GetValue());
}

/**
 * @brief Exercise collision handling, subtree validation and per-item reporting.
 * @param base Private test directory.
 * @throws std::exception If setup or a check fails.
 */
void CheckTransfers(const Fs::path& base) {
    /*
     * Verify empty folders, overlapping names and preflight of conflicting merges.
     */
    using Policy    = Workspace::ConflictPolicy;
    using Operation = Workspace::Operation;
    auto space      = Workspace::Open(base / "transfers").GetValue();
    WORKSPACE_CHECK(space.CreateDirectories("source/empty"));
    WORKSPACE_CHECK(space.WriteText("source/sub/a", "first"));
    WORKSPACE_CHECK(!space.CopyDirectory("source", "source/self"));
    WORKSPACE_CHECK(!space.Exists("source/self").GetValue());
    WORKSPACE_CHECK(!space.CopyDirectory("source/sub/a", "invalid"));
    WORKSPACE_CHECK(space.CopyDirectory("source", "target/copy"));
    WORKSPACE_CHECK(space.IsDirectory("target/copy/empty").GetValue());
    WORKSPACE_CHECK(space.ReadText("target/copy/sub/a").GetValue() == "first");
    WORKSPACE_CHECK(!space.CopyDirectory("source", "target/copy"));
    WORKSPACE_CHECK(space.CopyDirectory("source", "target/copy", Policy::SKIP).GetValue().empty());
    WORKSPACE_CHECK(space.WriteText("source/b", "next"));
    WORKSPACE_CHECK(!space.CopyDirectory("source", "target/copy", Policy::MERGE));
    WORKSPACE_CHECK(!space.Exists("target/copy/b").GetValue());
    WORKSPACE_CHECK(space.Remove("target/copy/sub/a").GetValue());
    WORKSPACE_CHECK(space.CopyDirectory("source", "target/copy", Policy::MERGE));
    WORKSPACE_CHECK(space.MoveDirectory("target/copy", "target/moved"));
    WORKSPACE_CHECK(space.IsFile("target/moved/b").GetValue());

    /*
     * Keep existing names intact unless overwrite was explicitly selected.
     */
    WORKSPACE_CHECK(space.WriteText("target/a.txt", "prior"));
    const auto renamed = space.CopyFileTo("source/b", "target/a.txt", Policy::AUTO_RENAME);
    WORKSPACE_CHECK(renamed && renamed.GetValue() == "target/a (1).txt");
    WORKSPACE_CHECK(space.GenerateUniquePath("target/a.txt").GetValue() == "target/a (2).txt");
    WORKSPACE_CHECK(space.ReadText("target/a.txt").GetValue() == "prior");
    auto beforeCopy = space.OpenFile("target/a.txt");
    WORKSPACE_CHECK(beforeCopy);
    WORKSPACE_CHECK(space.CopyFileTo("source/b", "target/a.txt", Policy::OVERWRITE));
    WORKSPACE_CHECK(beforeCopy.GetValue().GetLength().GetValue() == 5);
    WORKSPACE_CHECK(!beforeCopy.GetValue().Close());
    WORKSPACE_CHECK(space.ReadText("target/a.txt").GetValue() == "next");
    WORKSPACE_CHECK(!space.Move("source/b", "source/b", Policy::OVERWRITE));
    WORKSPACE_CHECK(space.WriteText("source/b", "moved"));
    auto beforeMove = space.OpenFile("target/a.txt");
    WORKSPACE_CHECK(beforeMove);
    WORKSPACE_CHECK(space.Move("source/b", "target/a.txt", Policy::OVERWRITE));
    WORKSPACE_CHECK(beforeMove.GetValue().GetLength().GetValue() == 4);
    WORKSPACE_CHECK(!beforeMove.GetValue().Close());
    WORKSPACE_CHECK(!space.Exists("source/b").GetValue());
    WORKSPACE_CHECK(space.ReadText("target/a.txt").GetValue() == "moved");

    /*
     * Cancellation, skipped items and failed operations have distinct report states.
     */
    const std::array<Workspace::BatchRequest, 3> requests{
        {{Operation::COPY, "target/a.txt", "result", Policy::SKIP},
         {Operation::MOVE, "missing", "other"},
         {Operation::REMOVE, "target/moved", {}, Policy::FAIL, true}}
    };
    const auto cancelled =
        space.RunBatch(requests, [](auto done, auto total) { return total == 3 && done < 1; })
            .GetValue();
    WORKSPACE_CHECK(cancelled.cancelled_ && cancelled.items_.size() == 1);
    WORKSPACE_CHECK(space.ReadText("result").GetValue() == "moved");
    const auto stopped = space.RunBatch(requests).GetValue();
    WORKSPACE_CHECK(
        stopped.items_.size() == 2 && stopped.failed_ == 1 && stopped.items_[0].skipped_);
    WORKSPACE_CHECK(space.Exists("target/moved").GetValue());
    const auto completed = space.RunBatch(requests, {}, false).GetValue();
    WORKSPACE_CHECK(
        completed.items_.size() == 3 && completed.failed_ == 1 && completed.items_[1].error_);
    WORKSPACE_CHECK(!space.Exists("target/moved").GetValue());
}

/**
 * @brief Reject traversal, embedded terminators, root removal and aliases to outside files.
 * @param base Private test directory containing both roots.
 * @throws std::exception If setup or a check fails.
 */
void CheckBoundary(const Fs::path& base) {
    /*
     * The sibling is a real directory with a file that must survive every attempt.
     */
    Workspace space;
    Workspace outside;
    WORKSPACE_CHECK(space.SetRoot(base / "inside"));
    WORKSPACE_CHECK(outside.SetRoot(base / "outside"));
    WORKSPACE_CHECK(outside.WriteText("guard", "unchanged"));
    WORKSPACE_CHECK(space.WriteText("local", "safe"));
    const Fs::path invalid(std::string("local\0extra", 11));
    const auto     guard = outside.GetRoot() / "guard";
    WORKSPACE_CHECK(!space.GetAbsolutePath(""));
    WORKSPACE_CHECK(!space.GetAbsolutePath(guard));
    WORKSPACE_CHECK(!space.GetAbsolutePath(space.GetRoot() / "local"));
    WORKSPACE_CHECK(!space.GetRelativePath(space.GetRoot() / "../outside/guard"));
    WORKSPACE_CHECK(!space.ReadFile("../outside/guard"));
    WORKSPACE_CHECK(!space.WriteText("unused/../../outside/guard", "changed"));
    WORKSPACE_CHECK(!space.Exists("unused").GetValue());
    WORKSPACE_CHECK(!space.CreateDirectories("../outside/sub"));
    WORKSPACE_CHECK(!space.CopyFileTo("local", "../outside/copy"));
    WORKSPACE_CHECK(!space.Move("local", guard));
    WORKSPACE_CHECK(!space.Remove("../outside/guard"));
    WORKSPACE_CHECK(!space.RemoveAll(".."));
    WORKSPACE_CHECK(!space.Remove("."));
    WORKSPACE_CHECK(!space.RemoveAll("././"));
    WORKSPACE_CHECK(!space.Move(".", "renamed"));
    WORKSPACE_CHECK(!space.SetRoot(invalid));
    WORKSPACE_CHECK(!space.GetAbsolutePath("missing/../local"));
    WORKSPACE_CHECK(!space.GetAbsolutePath(invalid));
    WORKSPACE_CHECK(!space.WriteText(invalid, "changed"));
    WORKSPACE_CHECK(!space.Remove(invalid));
    WORKSPACE_CHECK(space.ReadText("local").GetValue() == "safe");

#ifdef _WIN32
    /*
     * Reject Windows drive changes, aliases, alternate streams and trimmed components.
     */
    WORKSPACE_CHECK(!space.GetAbsolutePath("C:relative"));
    WORKSPACE_CHECK(!space.GetAbsolutePath("sub/C:/other"));
    WORKSPACE_CHECK(!space.GetAbsolutePath("local:stream"));
    WORKSPACE_CHECK(!space.GetAbsolutePath(".. /other"));
    WORKSPACE_CHECK(!space.GetAbsolutePath("nul.txt"));
#endif

#if defined(__APPLE__) || defined(__linux__)
    /*
     * Reading a FIFO as a file would block without a writer.
     */
    WORKSPACE_CHECK(mkfifo((space.GetRoot() / "pipe").c_str(), 0600) == 0);
    WORKSPACE_CHECK(!space.ReadFile("pipe"));
    WORKSPACE_CHECK(!space.WriteText("pipe", "changed"));
    WORKSPACE_CHECK(space.Remove("pipe").GetValue());
#endif

    /*
     * Never edit an outside inode through a hard link. Unlinking the alias is safe.
     */
    std::error_code error;
    Fs::create_hard_link(guard, space.GetRoot() / "alias", error);
#ifdef __EMSCRIPTEN__
    /*
     * MEMFS reports EMLINK when hard links are unavailable. Still run the checks
     * on any Emscripten filesystem which can actually create the alias.
     */
    WORKSPACE_CHECK(!error || error == std::errc::too_many_links);
#else
    WORKSPACE_CHECK(!error);
#endif
    if (!error) {
        WORKSPACE_CHECK(!space.ReadFile("alias"));
        WORKSPACE_CHECK(!space.WriteText("alias", "changed", Mode::APPEND));
        WORKSPACE_CHECK(!space.ResizeFile("alias", 0));
        WORKSPACE_CHECK(space.Remove("alias").GetValue());
    }
    WORKSPACE_CHECK(outside.ReadText("guard").GetValue() == "unchanged");
    WORKSPACE_CHECK(outside.List().GetValue().size() == 1);

    /*
     * Windows can require a separate privilege for symbolic link creation.
     */
    Fs::create_directory_symlink(outside.GetRoot(), space.GetRoot() / "escape", error);
#ifdef _WIN32
    if (error.value() == ERROR_PRIVILEGE_NOT_HELD) {
        return;
    }
#endif
    WORKSPACE_CHECK(!error);
    WORKSPACE_CHECK(space.Exists("escape").GetValue());
    WORKSPACE_CHECK(!space.IsDirectory("escape").GetValue());
    WORKSPACE_CHECK(!space.RenameDirectory("escape", "new"));
    WORKSPACE_CHECK(!space.DeleteDirectory("escape", true));
    WORKSPACE_CHECK(space.Exists("escape").GetValue());
    WORKSPACE_CHECK(!space.GetAbsolutePath("escape"));
    WORKSPACE_CHECK(!space.ReadFile("escape/guard"));
    WORKSPACE_CHECK(!space.GetRelativePath(space.GetRoot() / "escape/guard"));
    WORKSPACE_CHECK(!space.WriteText("escape/guard", "changed"));
    WORKSPACE_CHECK(!space.OpenFile("escape/guard"));
    WORKSPACE_CHECK(!space.CreateDirectories("escape/new"));
    WORKSPACE_CHECK(!space.List("escape"));
    WORKSPACE_CHECK(!space.OpenSubdirectory("escape/new", true));
    WORKSPACE_CHECK(!space.CreateTemporaryFile("escape"));
    WORKSPACE_CHECK(!space.CreateTemporaryDirectory("escape"));
    WORKSPACE_CHECK(!space.CopyDirectory("escape", "clone"));
    WORKSPACE_CHECK(!space.SetPermissions("escape/guard", Fs::perms::none));
    WORKSPACE_CHECK(!space.CopyFileTo("local", "escape/new"));
    WORKSPACE_CHECK(!space.Move("local", "escape/moved"));
    WORKSPACE_CHECK(!space.Remove("escape/guard"));
    WORKSPACE_CHECK(!space.RemoveAll("escape/"));
    WORKSPACE_CHECK(!space.RemoveAll("escape/."));
    WORKSPACE_CHECK(space.RemoveAll("escape").GetValue() == 1);

    /*
     * A recursive listing reports links as leaves, including dangling links and cycles.
     */
    WORKSPACE_CHECK(space.CreateDirectories("links"));
    Fs::create_symlink(guard, space.GetRoot() / "links/file");
    Fs::create_symlink(outside.GetRoot() / "missing", space.GetRoot() / "links/dangling");
    Fs::create_directory_symlink(space.GetRoot(), space.GetRoot() / "links/cycle");
    WORKSPACE_CHECK(space.GetType("links/file").GetValue() == Fs::file_type::symlink);
    WORKSPACE_CHECK(space.Exists("links/dangling").GetValue());
    WORKSPACE_CHECK(!space.WriteText("links/dangling", "changed"));
    WORKSPACE_CHECK(!space.ReadText("links/file"));
    WORKSPACE_CHECK(space.List("links", true).GetValue().size() == 3);
    WORKSPACE_CHECK(!space.CopyDirectory("links", "duplicate"));
    WORKSPACE_CHECK(!space.Exists("duplicate").GetValue());
    WORKSPACE_CHECK(space.Search("links").GetValue().empty());
    WORKSPACE_CHECK(space.DeleteDirectory("links", true).GetValue() == 4);

    /*
     * Replacing the bound root with an outside link invalidates further operations.
     */
    Fs::rename(space.GetRoot(), base / "saved");
    WORKSPACE_CHECK(!space.WriteText("missing-root/new", "changed"));
    WORKSPACE_CHECK(!Fs::exists(space.GetRoot()));
    Fs::create_directory_symlink(outside.GetRoot(), space.GetRoot());
    WORKSPACE_CHECK(!space.WriteText("guard", "changed"));
    WORKSPACE_CHECK(!space.RemoveAll("guard"));
    WORKSPACE_CHECK(outside.ReadText("guard").GetValue() == "unchanged");
    WORKSPACE_CHECK(outside.List().GetValue().size() == 1);
}

}

/**
 * @brief Run the filesystem checks inside one automatically cleaned test directory.
 * @return Zero on success or a nonzero exit status after reporting the failed check.
 */
int main() {
    try {
        /*
         * The owner outlives all workspaces, handles and outside sentinel files.
         */
        auto directory = XOS::Common::TemporaryDirectory::Create();
        WORKSPACE_CHECK(directory);
        const auto& base = directory.GetValue().Path();
        CheckBinding(base);
        CheckFiles(base);
        CheckDirectories(base);
        CheckTree(base);
        CheckInstances(base);
        CheckInspection(base);
        CheckStreams(base);
        CheckTransfers(base);
        CheckBoundary(base);
        WORKSPACE_CHECK(!directory.GetValue().Remove());
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Workspace check failed: %s\n", error.what());
        return 1;
    }
}
