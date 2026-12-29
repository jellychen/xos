/**
 * @file regression-tests.cc
 * @brief Exercises failure paths and compares optimized operations to simple reference results.
 */

#include "check.h"
#include "../../components/workspace/workspace.h"
#include "../../common/files/temporary-directory.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

namespace {

/**
 * @brief Native paths and operations for each isolated fixture.
 */
namespace Fs = std::filesystem;
using XOS::Workspace;

/**
 * @brief Ensure a stale binding cannot modify a new directory occupying the old path.
 * @param base Existing private parent directory.
 * @throws std::exception On fixture or assertion failure.
 */
void CheckReplacement(const Fs::path& base) {
    /*
     * Retain the original tree so both identities are live and cannot share an inode.
     */
    auto       parent   = Workspace::Open(base / "parent").GetValue();
    auto       old      = parent.OpenSubdirectory("source", true).GetValue();
    const auto original = old.GetDirectoryInfo().GetValue();
    WORKSPACE_CHECK(old.WriteText("data", "first"));
    WORKSPACE_CHECK(parent.RenameDirectory("source", "saved"));
    auto fresh = parent.OpenSubdirectory("source", true).GetValue();
    WORKSPACE_CHECK(fresh.WriteText("data", "second"));
    if (original.file_id_ && original.volume_id_) {
        WORKSPACE_CHECK(old.HasRoot() && !old.ValidateRoot());
        WORKSPACE_CHECK(!old.Remove("data"));
        WORKSPACE_CHECK(!old.WriteText("other", "unwanted"));
        WORKSPACE_CHECK(!old.OpenFile("data"));
        WORKSPACE_CHECK(!old.RemoveAll("sub"));
        WORKSPACE_CHECK(!old.Move("data", "changed"));
        WORKSPACE_CHECK(!old.CopyDirectory("sub", "other"));
        WORKSPACE_CHECK(!old.GetAbsolutePath("data"));
        WORKSPACE_CHECK(fresh.ReadText("data").GetValue() == "second");
    }

    /*
     * Explicit rebinding accepts the replacement, and the original is still accessible.
     */
    WORKSPACE_CHECK(old.SetRoot(fresh.GetRoot(), false));
    WORKSPACE_CHECK(old.ReadText("data").GetValue() == "second");
    WORKSPACE_CHECK(parent.ReadText("saved/data").GetValue() == "first");
}

/**
 * @brief Keep a batch on the initial root when a callback rebinds the caller.
 * @param base Existing private parent directory.
 * @throws std::exception On fixture or assertion failure.
 */
void CheckCallback(const Fs::path& base) {
    /*
     * Identical names make a redirected removal observable in either root.
     */
    auto       active = Workspace::Open(base / "active").GetValue();
    const auto bound  = active;
    const auto other  = Workspace::Open(base / "other").GetValue();
    WORKSPACE_CHECK(bound.WriteText("same", "first"));
    WORKSPACE_CHECK(other.WriteText("same", "second"));
    const std::array<Workspace::BatchRequest, 2> items{
        {{Workspace::Operation::COPY, "same", "backup"},
         {Workspace::Operation::REMOVE, "same", {}}}
    };
    const auto report = active.RunBatch(items, [&](std::size_t done, std::size_t) {
        if (done == 1) {
            WORKSPACE_CHECK(active.SetRoot(other.GetRoot()));
        }
        return true;
    });
    WORKSPACE_CHECK(report && report.GetValue().failed_ == 0);
    WORKSPACE_CHECK(!bound.Exists("same").GetValue());
    WORKSPACE_CHECK(bound.ReadText("backup").GetValue() == "first");
    WORKSPACE_CHECK(other.ReadText("same").GetValue() == "second");
}

/**
 * @brief Detect filesystem changes caused by invalid open options.
 * @param base Existing private parent directory.
 * @throws std::exception On fixture or assertion failure.
 */
void CheckInvalidOpen(const Fs::path& base) {
    /*
     * Truncation requires a writable file. Rejected options must leave no new parents.
     */
    const auto                   space = Workspace::Open(base).GetValue();
    XOS::Common::FileOpenOptions options;
    options.disposition_ = XOS::Common::FileDisposition::CREATE_OR_TRUNCATE;
    WORKSPACE_CHECK(!space.OpenFile("invalid/child", options));
    WORKSPACE_CHECK(!space.Exists("invalid").GetValue());
    options.access_ = XOS::Common::FileAccess::APPEND;
    WORKSPACE_CHECK(!space.OpenFile("invalid/child", options));
    WORKSPACE_CHECK(!space.Exists("invalid").GetValue());
    options.access_      = XOS::Common::FileAccess::WRITE;
    options.disposition_ = XOS::Common::FileDisposition::OPEN_OR_CREATE;
    WORKSPACE_CHECK(space.OpenFile("valid/sub/child", options));
    WORKSPACE_CHECK(space.IsFile("valid/sub/child").GetValue());
}

/**
 * @brief Compare bounded reads against the sequential parser at block and record boundaries.
 * @param base Existing private parent directory.
 * @throws std::exception On fixture or assertion failure.
 */
void CheckLines(const Fs::path& base) {
    /*
     * Place CR and LF in different blocks in both directions and include a bare final CR.
     */
    const auto                     space  = Workspace::Open(base).GetValue();
    constexpr std::size_t          kBlock = 64 * 1024;
    const std::vector<std::string> samples{
        "",
        "\n",
        "\n\n",
        "plain",
        "\r",
        "first\r\n\r\nlast\r",
        "\r\r\n\r\n",
        std::string("a\0b\nc\0d", 7),
        std::string(kBlock - 1, 'x') + "\r\nlast\n",
        "first\r\n" + std::string(kBlock - 1, 'y'),
        "a\n\n" + std::string(2 * kBlock + 1, 'z') + "\r\n\n"};
    for (const auto& sample : samples) {
        WORKSPACE_CHECK(space.WriteText("log", sample));
        const auto all = space.ReadLines("log").GetValue();
        for (std::size_t count = 0; count <= all.size() + 1; ++count) {
            const auto take  = std::min(count, all.size());
            const auto first = space.ReadFirstLines("log", count).GetValue();
            const auto last  = space.ReadLastLines("log", count).GetValue();
            WORKSPACE_CHECK(
                std::equal(first.begin(), first.end(), all.begin(), all.begin() + take));
            WORKSPACE_CHECK(std::equal(last.begin(), last.end(), all.end() - take, all.end()));
        }
    }

    /*
     * A short tail should not require loading a large unterminated prefix.
     */
    WORKSPACE_CHECK(!space.ReadLastLines("absent", 0));
#ifndef COMMON_PORTABLE
    WORKSPACE_CHECK(space.ResizeFile("log", 64 * 1024 * 1024));
    WORKSPACE_CHECK(space.AppendText("log", "\nlast\r\n"));
    const auto suffix = space.ReadLastLines("log", 1).GetValue();
    WORKSPACE_CHECK(suffix.size() == 1 && suffix.front() == "last");
#endif
}

/**
 * @brief Exercise overlapping prefixes, binary literals and independent file boundaries.
 * @param base Existing private parent directory.
 * @throws std::exception On fixture or assertion failure.
 */
void CheckTextSearch(const Fs::path& base) {
    const auto            space  = Workspace::Open(base).GetValue();
    constexpr std::size_t kBlock = 64 * 1024;
    const std::string     prefix(kBlock + 9, 'a');
    const std::string     suffix("\0\xff!", 3);
    const auto            needle = prefix + suffix;

    /*
     * Neither of the first two files matches on its own. The third one has many
     * false starts before a complete match spanning three read buffers.
     */
    WORKSPACE_CHECK(space.WriteText("a", "start" + prefix));
    WORKSPACE_CHECK(space.WriteText("b", suffix + prefix));
    WORKSPACE_CHECK(space.WriteText("sub/c", std::string(kBlock * 2 - 1, 'a') + suffix));
    WORKSPACE_CHECK(!space.SearchText(".", ""));
    WORKSPACE_CHECK(space.SearchText(".", needle).GetValue().empty());
    const auto hits = space.SearchText(".", needle, true).GetValue();
    WORKSPACE_CHECK(hits.size() == 1 && hits.front().relative_path_ == "sub/c");
    WORKSPACE_CHECK(space.SearchText(".", std::string_view("\0", 1), true).GetValue().size() == 2);
    WORKSPACE_CHECK(space.SearchText(".", "a", true).GetValue().size() == 3);
    WORKSPACE_CHECK(space.SearchText(".", needle + "?", true).GetValue().empty());
}

/**
 * @brief Compare every bounded sort with a slice of the corresponding unbounded result.
 * @param base Existing private parent directory.
 * @throws std::exception On fixture or assertion failure.
 */
void CheckPages(const Fs::path& base) {
    /*
     * Duplicate names and lengths require path tie breaking in both sort directions.
     */
    const auto space = Workspace::Open(base).GetValue();
    for (const auto parent : {"b", "a", "c/nested"}) {
        WORKSPACE_CHECK(space.WriteText(Fs::path(parent) / "one", "ab"));
        WORKSPACE_CHECK(space.WriteText(Fs::path(parent) / "two", "abcd"));
    }
    WORKSPACE_CHECK(space.GetChildCount().GetValue() == 3);
    WORKSPACE_CHECK(!space.GetChildCount("a/one"));
    WORKSPACE_CHECK(!space.ReplaceExtension("a/..txt", ""));
    WORKSPACE_CHECK(!space.ReplaceExtension("...txt", ""));
    WORKSPACE_CHECK(space.ReplaceExtension("a/.env.txt", "").GetValue() == "a/.env");

    /*
     * Cover exact, partial, empty and overflowing pages without allocating from a limit.
     */
    using Sort                                    = Workspace::SortBy;
    constexpr auto                       kMaximum = (std::numeric_limits<std::size_t>::max)();
    constexpr std::array<std::size_t, 6> kOffsets{0, 1, 4, 9, 10, kMaximum};
    constexpr std::array<std::size_t, 4> kLimits{0, 1, 3, kMaximum};
    for (const auto key : {Sort::PATH, Sort::NAME, Sort::SIZE, Sort::MODIFIED}) {
        for (const bool descending : {false, true}) {
            Workspace::SearchOptions options;
            options.recursive_  = true;
            options.sort_by_    = key;
            options.descending_ = descending;
            const auto all      = space.Search(".", options).GetValue();
            WORKSPACE_CHECK(all.size() == 10);
            for (const auto offset : kOffsets) {
                for (const auto limit : kLimits) {
                    options.offset_  = offset;
                    options.limit_   = limit;
                    const auto page  = space.Search(".", options).GetValue();
                    const auto start = std::min(offset, all.size());
                    WORKSPACE_CHECK(page.size() == std::min(limit, all.size() - start));
                    for (std::size_t i = 0; i < page.size(); ++i) {
                        WORKSPACE_CHECK(page[i].relative_path_ == all[start + i].relative_path_);
                    }
                }
            }
        }
    }
    Workspace::SearchOptions invalid;
    invalid.sort_by_ = static_cast<Sort>(-1);
    WORKSPACE_CHECK(!space.Search(".", invalid));
}

/**
 * @brief Run one named regression without sharing files with other cases.
 * @param name Test name supplied by xmake.
 * @param base Private temporary parent.
 * @throws std::exception On unknown names, setup failures or mismatches.
 */
void RunCase(std::string_view name, const Fs::path& base) {
    if (name == "replacement") {
        CheckReplacement(base);
    } else if (name == "callback") {
        CheckCallback(base);
    } else if (name == "invalid-open") {
        CheckInvalidOpen(base);
    } else if (name == "lines") {
        CheckLines(base);
    } else if (name == "text-search") {
        CheckTextSearch(base);
    } else if (name == "pagination") {
        CheckPages(base);
    } else {
        throw std::invalid_argument("unknown workspace regression");
    }
}

}

/**
 * @brief Own the test fixture and print the failing expression when a check fails.
 * @param argc Argument count including the executable name.
 * @param argv Argument vector containing one case name.
 * @return Zero for a passing case or one for a failed case.
 */
int main(int argc, char** argv) {
    try {
        WORKSPACE_CHECK(argc == 2);

        /*
         * Keep temporary storage alive until all handles and workspaces have been destroyed.
         */
        auto fixture = XOS::Common::TemporaryDirectory::Create().GetValue();
        RunCase(argv[1], fixture.Path());
        WORKSPACE_CHECK(!fixture.Remove());
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
