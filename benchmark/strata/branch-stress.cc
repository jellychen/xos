/**
 * @file branch-stress.cc
 * @brief Independent byte images for randomized branch histories and external merge comparisons.
 */

#include "backend.h"

#include <components/strata/fs/dev-cxx.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <random>
#include <set>

namespace {

using namespace XOS::Strata;
using Dev::Status;
using Dev::Workspace;
using Id    = std::int64_t;
using Bytes = std::vector<unsigned char>;
using Tree  = std::map<std::string, Bytes>;
using Path  = std::filesystem::path;

Id                reads = 0, checked = 0, operations = 0;
std::array<Id, 8> workload{};

/**
 * @brief Stop at the first unexpected status or content mismatch.
 * @param valid Checked invariant.
 * @param line Failing source line.
 */
void Check(bool valid, int line) {
    if (!valid) {
        std::fprintf(
            stderr,
            "Branch stress failed line=%d operation=%lld errno=%d\n",
            line,
            static_cast<long long>(operations),
            errno);
        std::abort();
    }
}

#define STRATA_CHECK(test) Check((test), __LINE__)
#define STRATA_OK(call) STRATA_CHECK((call) == Status::SUCCESS)

/**
 * @brief Check file names, exact lengths, contents and absence of unexpected names.
 * @param work Open workspace.
 * @param expected Reference namespace independent of Strata.
 * @param id Zero for the live namespace, otherwise a retained snapshot.
 */
void Verify(Workspace& work, const Tree& expected, Id id = 0) {
    std::vector<std::string> names, entries;
    Bytes                    data;
    for (const auto& [name, bytes] : expected) {
        names.emplace_back(name.substr(1));
        const auto result = id ? work.At(id).ReadFile(name, data) : work.ReadFile(name, data);
        if (result != Status::SUCCESS || bytes != data) {
            std::fprintf(
                stderr,
                "version=%lld path=%s status=%d expected=%zu actual=%zu\n",
                static_cast<long long>(id),
                name.c_str(),
                static_cast<int>(result),
                bytes.size(),
                data.size());
            STRATA_CHECK(false);
        }
        ++reads;
        checked += static_cast<Id>(bytes.size());
    }
    STRATA_OK(id ? work.At(id).List("/", entries) : work.List("/", entries));
    STRATA_CHECK(names == entries);
}

/**
 * @brief Generate opaque input with an embedded NUL in every nonempty image.
 * @param random Reproducible generator.
 * @param length Desired size.
 * @return Independent data bytes.
 */
Bytes Data(std::mt19937& random, std::size_t length) {
    Bytes data(length);
    for (auto& value : data) {
        value = static_cast<unsigned char>(random());
    }
    if (!data.empty()) {
        data.front() = 0;
    }
    return data;
}

/**
 * @brief Execute random create, unlink, re-create, truncate, append, offset write and read
 * operations.
 * @param work Selected branch.
 * @param image Independently maintained complete contents.
 * @param random Deterministic generator.
 * @param files Number of reusable names.
 * @param count Operations to perform.
 */
void Modify(Workspace& work, Tree& image, std::mt19937& random, unsigned files, unsigned count) {
    Dev::File file(work);
    for (unsigned i = 0; i < count; ++i) {
        ++operations;
        const auto     name   = "/n" + std::to_string(random() % files);
        const bool     exists = image.contains(name);
        const unsigned op     = exists ? random() % 8 : 0;
        ++workload[op];
        if (op == 1 || op == 2) {
            STRATA_OK(work.RemoveFile(name));
            image.erase(name);
            Version missing;
            STRATA_CHECK(work.Stat(name, missing) == Status::NOT_FOUND);
            if (op == 1) {
                continue;
            }
        }
        auto& bytes = image[name];
        if (op <= 2) {
            bytes = Data(random, random() % 2049);
            STRATA_OK(work.WriteFile(name, bytes));
        } else if (op == 3 || op == 4) {
            const std::size_t size = op == 3 ? 0 : random() % 4097;
            STRATA_OK(work.Truncate(name, static_cast<Id>(size)));
            bytes.resize(size);
        } else {
            STRATA_OK(file.Open(name, O_RDWR));
            std::size_t copied = 0;
            if (op == 5) {
                const auto start = std::min<std::size_t>(random() % 4097, bytes.size());
                Bytes      out(1 + random() % 8192);
                STRATA_OK(file.ReadAt(start, out, copied));
                STRATA_CHECK(copied == std::min(out.size(), bytes.size() - start));
                STRATA_CHECK(std::equal(out.begin(), out.begin() + copied, bytes.begin() + start));
                ++reads;
                checked += static_cast<Id>(copied);
            } else {
                const std::size_t start = op == 6 ? bytes.size() : random() % 4097;
                auto              part  = Data(random, 1 + random() % 1024);
                STRATA_OK(file.WriteAt(start, part, copied));
                STRATA_CHECK(copied == part.size());
                bytes.resize(std::max(bytes.size(), start + part.size()));
                std::copy(part.begin(), part.end(), bytes.begin() + start);
            }
            STRATA_OK(file.Close());
        }
    }
}

/**
 * @brief Look up an independent reference image while distinguishing absence and zero length.
 * @param image Reference namespace.
 * @param name Absolute path.
 * @return Borrowed contents or null.
 */
const Bytes* Lookup(const Tree& image, const std::string& name) {
    auto at = image.find(name);
    return at == image.end() ? nullptr : &at->second;
}

/**
 * @brief Compare two optional byte streams with exact deletion semantics.
 * @param a First value.
 * @param b Second value.
 * @return True only when both are absent or contain identical bytes.
 */
bool Equal(const Bytes* a, const Bytes* b) {
    return a && b ? *a == *b : a == b;
}

/**
 * @brief Simulate all binary decisions without using volume metadata, diffs or page hashes.
 * @param base Common reference tree.
 * @param left Destination image.
 * @param right Incoming image.
 * @param options Exact path choices to submit on retry.
 * @param round Unique suffix for keep-both names.
 * @return Expected result after the explicit conflict resolution.
 */
Tree Resolve(
    const Tree&    base,
    const Tree&    left,
    const Tree&    right,
    BranchOptions& options,
    int            round) {
    std::set<std::string> paths;
    for (const auto* state : {&base, &left, &right}) {
        for (const auto& entry : *state) {
            paths.insert(entry.first);
        }
    }
    Tree result;
    for (const auto& name : paths) {
        auto        before = Lookup(base, name), a = Lookup(left, name), b = Lookup(right, name);
        const auto* winner = a;
        if (Equal(a, before)) {
            winner = b;
        } else if (!Equal(b, before) && !Equal(a, b)) {
            const auto ordinal = options.choices_.size();
            if (a && b && ordinal % 7 == 0) {
                const auto save = "/extra-" + std::to_string(round) + name.substr(1);
                options.choices_.push_back({name, Resolution::KEEP_BOTH, save});
                result.emplace(save, *b);
            } else if (ordinal % 2) {
                options.choices_.push_back({name, Resolution::TAKE_SOURCE, {}});
                winner = b;
            } else {
                options.choices_.push_back({name, Resolution::KEEP_DESTINATION, {}});
            }
        }
        if (winner) {
            result.emplace(name, *winner);
        }
    }
    return result;
}

/**
 * @brief Build a multi-generation history, check every conflict and reopen after pruning.
 * @param path Fresh test volume.
 * @param seed Replay seed.
 * @param files Number of initial names.
 * @param rounds Number of pairs of divergent branches.
 */
void Exercise(const Path& path, unsigned seed, unsigned files, int rounds) {
    Workspace          work;
    std::mt19937       random(seed);
    std::map<Id, Tree> states;
    STRATA_OK(work.Open(path, TestOptions()));
    STRATA_OK(work.SetRetention(rounds * 3 + 1));
    Tree initial;
    for (unsigned i = 0; i < files; ++i) {
        const auto name  = "/n" + std::to_string(i);
        auto&      bytes = initial[name];
        bytes            = Data(random, 1 + random() % 2048);
        STRATA_OK(work.WriteFile(name, bytes));
    }
    Id head = 0, conflicts = 0;
    STRATA_OK(work.CreateVersion(head));
    states.emplace(head, std::move(initial));
    for (int round = 0; round < rounds; ++round) {
        const auto  a = "a" + std::to_string(round), b = "b" + std::to_string(round);
        const auto& base = states.at(head);
        STRATA_OK(work.ForkBranch(a));
        STRATA_OK(work.ForkBranch(b));
        Id left = 0, right = 0;
        for (const auto& name : {a, b}) {
            STRATA_OK(work.CheckoutBranch(name));
            Verify(work, base);
            Tree edited = base;
            Modify(work, edited, random, files, files);
            Verify(work, edited);
            auto& id = name == a ? left : right;
            STRATA_OK(work.CreateVersion(id, name));
            states.emplace(id, std::move(edited));
        }
        BranchResult  report;
        BranchOptions options{.expected_ = left, .expected_source_ = right};
        auto          merged = Resolve(base, states.at(left), states.at(right), options, round);
        const auto    count  = options.choices_.size();
        STRATA_CHECK(count > 0);
        STRATA_CHECK(work.MergeBranch(a, b, report) == Status::CONFLICT);
        if (report.conflict_count_ != static_cast<Id>(count)) {
            std::fprintf(
                stderr,
                "expected conflicts=%zu actual=%lld\n",
                count,
                static_cast<long long>(report.conflict_count_));
            STRATA_CHECK(false);
        }
        STRATA_CHECK(report.head_ == left && report.source_ == right && report.base_ == head);
        STRATA_CHECK(report.conflicts_.size() == std::min<std::size_t>(count, 20));
        for (std::size_t i = 0; i < report.conflicts_.size(); ++i) {
            STRATA_CHECK(report.conflicts_[i] == options.choices_[i].path_);
        }
        conflicts += report.conflict_count_;
        Branch unchanged;
        STRATA_OK(work.GetBranch(a, unchanged));
        STRATA_CHECK(unchanged.head_ == left);
        Verify(work, states.at(right));
        Verify(work, states.at(left), left);
        STRATA_OK(work.MergeBranch(a, b, report, options));
        const auto replaced = std::ranges::count_if(options.choices_, [](const auto& choice) {
            return choice.resolution_ != Resolution::KEEP_BOTH;
        });
        STRATA_CHECK(report.head_ > right && report.overwritten_count_ == replaced);
        const auto next = report.head_;
        states.emplace(next, std::move(merged));
        Verify(work, states.at(next), next);
        Verify(work, states.at(right));
        STRATA_OK(work.PublishBranch(a, report, {.expected_ = head, .expected_source_ = next}));
        STRATA_CHECK(report.head_ == next);
        STRATA_OK(work.CheckoutBranch("main"));
        STRATA_OK(work.RemoveBranch(a));
        STRATA_OK(work.RemoveBranch(b));
        for (auto id : {left, head, right, next}) {
            STRATA_OK(work.Rollback(id));
            Verify(work, states.at(id));
        }
        STRATA_OK(work.CheckoutBranch("main"));
        head = next;
        STRATA_OK(work.Flush());
        STRATA_OK(work.TriggerGc());
        STRATA_OK(work.WaitForGc());
        std::printf(
            "%u,%d,%lld,%lld,%zu,%lld,%lld,%lld\n",
            seed,
            round + 1,
            static_cast<long long>(operations),
            static_cast<long long>(head),
            states.size(),
            static_cast<long long>(conflicts),
            static_cast<long long>(reads),
            static_cast<long long>(checked));
        std::fflush(stdout);
    }
    STRATA_OK(work.Compact());
    STRATA_OK(work.Shutdown());
    Workspace reopened;
    STRATA_OK(reopened.Open(path, TestOptions()));
    std::vector<Snapshot> history;
    STRATA_OK(reopened.GetVersions(history));
    STRATA_CHECK(history.size() == states.size());
    for (const auto& [id, image] : states) {
        Verify(reopened, image, id);
    }
    const auto keep = std::min<std::size_t>(states.size(), 7);
    STRATA_OK(reopened.SetRetention(static_cast<Id>(keep)));
    STRATA_OK(reopened.Compact());
    STRATA_OK(reopened.GetVersions(history));
    STRATA_CHECK(history.size() == keep);
    for (const auto& version : history) {
        Verify(reopened, states.at(version.version_), version.version_);
    }
    STRATA_OK(reopened.VerifyStorage());
    STRATA_OK(reopened.Shutdown());
    std::fprintf(
        stderr,
        "passed seed=%u versions=%zu retained=%zu reads=%lld bytes=%lld ops",
        seed,
        states.size(),
        keep,
        static_cast<long long>(reads),
        static_cast<long long>(checked));
    for (auto n : workload) {
        std::fprintf(stderr, " %lld", static_cast<long long>(n));
    }
    std::fputc('\n', stderr);
}

/**
 * @brief Consume the same three byte streams used by the external merge oracle.
 * @param root Private directory containing base, left, right and optional rules.
 * @param name Name of the single disputed path.
 */
void Sample(const Path& root, const std::string& name) {
    STRATA_CHECK(!name.empty() && name.find('/') == name.npos);
    Workspace work;
    STRATA_OK(work.Open(root / "sample.strata", TestOptions()));
    const auto path = "/" + name;
    const auto put  = [&](const Path& source, const std::string& destination) {
        std::ifstream input(source, std::ios::binary);
        STRATA_CHECK(input.is_open());
        const std::string bytes((std::istreambuf_iterator<char>(input)), {});
        STRATA_CHECK(!input.bad() && bytes.size() == std::filesystem::file_size(source));
        STRATA_OK(work.WriteFile(destination, bytes));
    };
    const bool present = std::filesystem::exists(root / "base");
    if (present) {
        put(root / "base", path);
    }
    for (const auto* rule : {".lww", ".rules"}) {
        if (std::filesystem::exists(root / rule)) {
            put(root / rule, "/" + std::string(rule));
        }
    }
    STRATA_OK(work.WriteFile("/initial", "base"));
    Id base = 0, a = 0, b = 0;
    STRATA_OK(work.CreateVersion(base));
    for (const std::string side : {"left", "right"}) {
        STRATA_OK(work.ForkBranch(side));
        STRATA_OK(work.CheckoutBranch(side));
        if (std::filesystem::exists(root / side)) {
            put(root / side, path);
        } else if (present) {
            STRATA_OK(work.RemoveFile(path));
        }
        STRATA_OK(work.WriteFile("/" + side, side));
        STRATA_OK(work.CreateVersion(side == "left" ? a : b));
    }
    BranchResult result;
    const auto   status   = work.MergeBranch("left", "right", result);
    const bool   conflict = status == Status::CONFLICT;
    STRATA_CHECK(conflict || status == Status::SUCCESS);
    STRATA_CHECK(result.previous_ == a && result.source_ == b && result.base_ == base);
    if (conflict) {
        STRATA_CHECK(
            result.head_ == a && result.conflict_count_ == 1 && result.conflicts_.front() == path);
    }
    STRATA_OK(work.Flush());
    STRATA_OK(work.Shutdown());
    Workspace again;
    STRATA_OK(again.Open(root / "sample.strata", TestOptions()));
    Branch row;
    STRATA_OK(again.GetBranch("left", row));
    STRATA_CHECK(row.head_ == result.head_);
    Bytes      data;
    const auto read = again.At(row.head_).ReadFile(path, data);
    if (read == Status::SUCCESS) {
        std::ofstream output(root / "actual", std::ios::binary);
        if (!data.empty()) {
            output.write(reinterpret_cast<const char*>(data.data()), data.size());
        }
        output.close();
        STRATA_CHECK(output.good());
    } else {
        STRATA_CHECK(read == Status::NOT_FOUND);
    }
    STRATA_OK(again.VerifyStorage());
    STRATA_OK(again.Shutdown());
    std::printf(
        "%s,%lld\n",
        conflict ? "conflict" : "clean",
        static_cast<long long>(result.overwritten_count_));
}

}

/**
 * @brief Run a reproducible test without reusing any user volume.
 * @param argc Number of command arguments.
 * @param argv Replay seed, name count and branch rounds.
 * @return Zero only after all checks succeeded.
 */
int main(int argc, char** argv) {
    if (argc == 4 && std::string_view(argv[1]) == "sample") {
        Sample(argv[2], argv[3]);
        return 0;
    }
    const auto root = std::filesystem::temp_directory_path() /
                      ("strata-branch-stress-" + std::to_string(std::random_device{}()));
    STRATA_CHECK(std::filesystem::create_directory(root));
    const unsigned seed   = argc > 1 ? std::strtoul(argv[1], nullptr, 10) : 1729;
    const unsigned files  = argc > 2 ? std::strtoul(argv[2], nullptr, 10) : 64;
    const int      rounds = argc > 3 ? std::atoi(argv[3]) : 3;
    STRATA_CHECK(files >= 32 && files <= 100000 && rounds > 0 && rounds <= 1000);
    std::puts("seed,round,operations,head,versions,conflicts,reads,bytes");
    Exercise(root / "data", seed, files, rounds);
    STRATA_CHECK(std::filesystem::remove_all(root) > 0);
    return 0;
}
