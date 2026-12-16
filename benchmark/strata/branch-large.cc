/**
 * @file branch-large.cc
 * @brief Verify large streamed and sparse binary histories without retaining a second large file.
 */

#include "backend.h"

#include <components/strata/fs/dev-cxx.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <random>

namespace {

using namespace XOS::Strata;
using Dev::Status;
using Dev::Workspace;
using Id    = std::int64_t;
using Bytes = std::vector<unsigned char>;
using Edits = std::vector<std::pair<Id, Bytes>>;
using Path  = std::filesystem::path;

constexpr Id kMiB    = 1 << 20;
constexpr Id kLimit  = 1LL << 44;
constexpr Id kPage   = 65536;
Id           checked = 0, reads = 0;

/**
 * @brief Stop without accepting partial verification.
 * @param valid Success condition.
 * @param line Failing source line.
 */
void Check(bool valid, int line) {
    if (!valid) {
        std::fprintf(
            stderr,
            "Large history mismatch line=%d errno=%d reads=%lld bytes=%lld\n",
            line,
            errno,
            static_cast<long long>(reads),
            static_cast<long long>(checked));
        std::abort();
    }
}

#define STRATA_CHECK(test) Check((test), __LINE__)
#define STRATA_OK(call) STRATA_CHECK((call) == Status::SUCCESS)

/**
 * @brief Regenerate one independently seeded MiB of the original file.
 * @param block Zero-based MiB number.
 * @param bytes Complete output chunk.
 */
void Fill(Id block, Bytes& bytes) {
    std::mt19937_64 random(31337 + block);
    bytes.resize(kMiB);
    for (std::size_t i = 0; i < bytes.size(); i += 8) {
        const auto word = random();
        std::memcpy(bytes.data() + i, &word, 8);
    }
}

/**
 * @brief Read one exact interval from a selected file and compare with independent bytes.
 * @param work Open workspace.
 * @param id Historical revision or zero for live.
 * @param file Open live handle when id is zero.
 * @param name Absolute path.
 * @param offset Byte position.
 * @param expected Expected contents.
 * @param out Reused read buffer.
 */
void Compare(
    Workspace&         work,
    Id                 id,
    Dev::File&         file,
    const std::string& name,
    Id                 offset,
    const Bytes&       expected,
    Bytes&             out) {
    out.resize(expected.size());
    std::size_t copied = 0;
    STRATA_OK(id ? work.At(id).Read(name, out, copied, offset) : file.ReadAt(offset, out, copied));
    if (copied != expected.size() || out != expected) {
        std::fprintf(
            stderr,
            "file=%s revision=%lld offset=%lld copied=%zu expected=%zu\n",
            name.c_str(),
            static_cast<long long>(id),
            static_cast<long long>(offset),
            copied,
            expected.size());
        STRATA_CHECK(false);
    }
    ++reads;
    checked += static_cast<Id>(copied);
}

/**
 * @brief Read all non-sparse bytes, replaying each overlapping edit in issue order.
 * @param work Open volume.
 * @param id Revision, or zero for live.
 * @param name File to compare.
 * @param length Logical size to verify.
 * @param edits Recorded offset writes for this version only.
 */
void Dense(Workspace& work, Id id, const std::string& name, Id length, const Edits& edits) {
    Version info;
    STRATA_OK(id ? work.At(id).Stat(name, info) : work.Stat(name, info));
    STRATA_CHECK(info.size_ == length);
    Dev::File file(work);
    if (!id) {
        STRATA_OK(file.Open(name));
    }
    Bytes reference, actual;
    for (Id start = 0; start < length; start += kMiB) {
        Fill(start / kMiB, reference);
        const auto limit = std::min(length, start + kMiB);
        reference.resize(static_cast<std::size_t>(limit - start));
        for (const auto& [position, patch] : edits) {
            const auto a = std::max(start, position);
            const auto b = std::min(limit, position + static_cast<Id>(patch.size()));
            if (a < b) {
                std::memcpy(reference.data() + a - start, patch.data() + a - position, b - a);
            }
        }
        Compare(work, id, file, name, start, reference, actual);
    }
    if (!id) {
        STRATA_OK(file.Close());
    }
}

/**
 * @brief Write and immediately reread random overlapping patches and deliberate boundary crossings.
 * @param work Active branch.
 * @param seed Replay seed.
 * @param length Length of the original dense file.
 * @param count Number of writes.
 * @param edits Record each successful write in chronological order.
 */
void Patch(Workspace& work, unsigned seed, Id length, int count, Edits& edits) {
    std::mt19937_64 random(seed);
    Dev::File       file(work);
    STRATA_OK(file.Open("/media", O_RDWR));
    Bytes actual;
    for (int i = 0; i < count; ++i) {
        const std::size_t size  = i % 31 == 0 ? 65539 : i % 11 == 0 ? 1 : 4096;
        const auto        start = i < 4    ? (1LL << (i + 16)) - 1
                                  : i == 4 ? 16 * kMiB - 1
                                           : static_cast<Id>(random() % (length - size));
        auto& [offset, bytes]   = edits.emplace_back(start, Bytes(size));
        for (auto& byte : bytes) {
            byte = static_cast<unsigned char>(random());
        }
        std::size_t written = 0;
        STRATA_OK(file.WriteAt(offset, bytes, written));
        STRATA_CHECK(written == bytes.size());
        Compare(work, 0, file, "/media", offset, bytes, actual);
    }
    STRATA_OK(file.Close());
}

/**
 * @brief Check every written sparse range, adjacent holes and unrelated zero-filled addresses.
 * @param work Open workspace.
 * @param id Snapshot or live view.
 * @param blocks Independent non-overlapping writes.
 */
void Sparse(Workspace& work, Id id, const std::map<Id, Bytes>& blocks) {
    Version info;
    STRATA_OK(id ? work.At(id).Stat("/huge", info) : work.Stat("/huge", info));
    STRATA_CHECK(info.size_ == kLimit);
    Dev::File file(work);
    if (!id) {
        STRATA_OK(file.Open("/huge"));
    }
    Bytes       actual;
    const Bytes zeros(8192, 0);
    for (const auto& [offset, bytes] : blocks) {
        Compare(work, id, file, "/huge", offset, bytes, actual);
        Compare(work, id, file, "/huge", offset - 8192, zeros, actual);
    }
    for (Id i = 0; i < 256; ++i) {
        Compare(work, id, file, "/huge", i * (kLimit / 256), zeros, actual);
    }
    if (!id) {
        STRATA_OK(file.Close());
    }
}

/**
 * @brief Drive divergent updates, conflict refusal, resolution, destruction and restoration.
 * @param path Temporary test volume.
 * @param size Dense original byte count.
 * @param count Random patches per branch.
 */
void Run(const Path& path, Id size, int count) {
    Workspace work;
    STRATA_OK(work.Open(path, TestOptions()));
    Dev::File file(work);
    STRATA_OK(file.Open("/media", O_CREAT | O_RDWR));
    Bytes       data;
    std::size_t written = 0;
    for (Id i = 0; i < size / kMiB; ++i) {
        Fill(i, data);
        STRATA_OK(file.Write(data, written));
        STRATA_CHECK(written == data.size());
    }
    STRATA_OK(file.Close());
    std::map<Id, Bytes> sparse;
    std::mt19937_64     random(64972);
    STRATA_OK(file.Open("/huge", O_CREAT | O_RDWR));
    for (int i = 0; i < 512; ++i) {
        const Id position =
            i == 511 ? kLimit - 4096
                     : static_cast<Id>(random() % (kLimit / kMiB - 1)) * kMiB + kPage - 17;
        auto& bytes = sparse[position];
        bytes.assign(4096, static_cast<unsigned char>(1 + i % 254));
        STRATA_OK(file.WriteAt(position, bytes, written));
        STRATA_CHECK(written == bytes.size());
    }
    STRATA_OK(file.Close());
    Id base = 0, a = 0, b = 0, cleared = 0, removed = 0, replaced = 0;
    STRATA_OK(work.CreateVersion(base));
    Sparse(work, base, sparse);
    STRATA_OK(work.ForkBranch("left"));
    STRATA_OK(work.ForkBranch("right"));
    Edits left, right;
    STRATA_OK(work.CheckoutBranch("left"));
    Patch(work, 5441, size, count, left);
    STRATA_OK(work.CreateVersion(a));
    STRATA_OK(work.CheckoutBranch("right"));
    Patch(work, 7891, size, count, right);
    const auto shortSize = size - 7 * kMiB - 997;
    STRATA_OK(work.Truncate("/media", shortSize));
    STRATA_OK(work.CreateVersion(b));
    BranchResult result;
    STRATA_CHECK(work.MergeBranch("left", "right", result) == Status::CONFLICT);
    STRATA_CHECK(
        result.head_ == a && result.conflict_count_ == 1 && result.conflicts_[0] == "/media");
    STRATA_OK(work.MergeBranch(
        "left",
        "right",
        result,
        {.expected_        = a,
         .expected_source_ = b,
         .choices_         = {{"/media", Resolution::KEEP_BOTH, "/alternative"}}}));
    const auto merged = result.head_;
    STRATA_OK(work.CheckoutBranch("left"));
    Dense(work, 0, "/media", size, left);
    Dense(work, 0, "/alternative", shortSize, right);
    STRATA_OK(work.Truncate("/media", 0));
    STRATA_OK(work.Truncate("/huge", 0));
    STRATA_OK(work.CreateVersion(cleared));
    STRATA_OK(work.RemoveFile("/media"));
    STRATA_OK(work.RemoveFile("/huge"));
    STRATA_OK(work.RemoveFile("/alternative"));
    STRATA_OK(work.CreateVersion(removed));
    STRATA_OK(work.WriteFile("/media", "replacement"));
    STRATA_OK(work.WriteFile("/huge", "new"));
    STRATA_OK(work.CreateVersion(replaced));
    STRATA_OK(work.TriggerGc());
    STRATA_OK(work.WaitForGc());
    STRATA_OK(work.Compact());
    STRATA_OK(work.Shutdown());

    Workspace check;
    STRATA_OK(check.Open(path, TestOptions()));
    Dense(check, base, "/media", size, {});
    Dense(check, a, "/media", size, left);
    Dense(check, b, "/media", shortSize, right);
    Dense(check, merged, "/media", size, left);
    Dense(check, merged, "/alternative", shortSize, right);
    Dense(check, cleared, "/alternative", shortSize, right);
    for (const auto version : {base, a, b, merged}) {
        Sparse(check, version, sparse);
    }
    for (const auto version : {removed, cleared, b, a, base, merged, replaced}) {
        STRATA_OK(check.Rollback(version));
        if (version == removed) {
            std::vector<std::string> names;
            STRATA_OK(check.List("/", names));
            STRATA_CHECK(names.empty());
        } else if (version == cleared) {
            Dense(check, 0, "/media", 0, {});
            Dense(check, 0, "/huge", 0, {});
        } else if (version == replaced) {
            Bytes bytes;
            STRATA_OK(check.ReadFile("/media", bytes));
            STRATA_CHECK(
                std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()) ==
                "replacement");
            STRATA_OK(check.ReadFile("/huge", bytes));
            STRATA_CHECK(bytes == Bytes({'n', 'e', 'w'}));
        } else {
            Sparse(check, 0, sparse);
            if (version == base) {
                Dense(check, 0, "/media", size, {});
            } else if (version == b) {
                Dense(check, 0, "/media", shortSize, right);
            } else {
                Dense(check, 0, "/media", size, left);
            }
            if (version == merged) {
                Dense(check, 0, "/alternative", shortSize, right);
            }
        }
    }
    STRATA_OK(check.VerifyStorage());
    STRATA_OK(check.Shutdown());
    std::puts(
        "dense_bytes,sparse_logical_bytes,sparse_ranges,random_updates,versions,rollbacks,reads,"
        "compared_bytes,volume_length");
    std::printf(
        "%lld,%lld,%zu,%d,7,7,%lld,%lld,%llu\n",
        static_cast<long long>(size),
        static_cast<long long>(kLimit),
        sparse.size(),
        count * 2,
        static_cast<long long>(reads),
        static_cast<long long>(checked),
        static_cast<unsigned long long>(std::filesystem::file_size(path)));
}

}

/**
 * @brief Use a private volume and bound the command arguments.
 * @param argc Number of command arguments.
 * @param argv Optional dense size in MiB and writes per branch.
 * @return Zero after all checks pass.
 */
int main(int argc, char** argv) {
    const int size  = argc > 1 ? std::atoi(argv[1]) : 64;
    const int count = argc > 2 ? std::atoi(argv[2]) : 256;
    STRATA_CHECK(size >= 32 && size <= 4096 && count >= 8 && count <= 50000);
    const auto root = std::filesystem::temp_directory_path() /
                      ("strata-large-" + std::to_string(std::random_device{}()));
    STRATA_CHECK(std::filesystem::create_directory(root));
    Run(root / "volume", size * kMiB, count);
    STRATA_CHECK(std::filesystem::remove_all(root) > 0);
    return 0;
}
