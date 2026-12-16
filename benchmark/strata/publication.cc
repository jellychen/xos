/**
 * @file publication.cc
 * @brief Verify the two parents of a publication without exposing extra file versions.
 */

#include "backend.h"
#include "workspace-fixture.h"

#include <components/strata/fs/container.h>
#include <components/strata/fs/dev.doctor.h>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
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
using Id   = std::int64_t;
using Path = std::filesystem::path;
using Tree = std::map<std::string, std::string>;

/**
 * @brief Abort an isolated fixture on any error or incorrect data.
 * @param valid Required condition.
 * @param line Location of the failed check.
 */
void Check(bool valid, int line) {
    if (!valid) {
        std::fprintf(stderr, "Publication failure at %d errno=%d\n", line, errno);
        std::abort();
    }
}

#define PUB_CHECK(value) Check((value), __LINE__)
#define PUB_OK(expr) PUB_CHECK((expr) == Status::SUCCESS)

/**
 * @brief Compare every entry and byte of an immutable revision or current view.
 * @param work Open test workspace.
 * @param revision Visible snapshot id, zero for the selected view.
 * @param expected Full flat tree keyed by single path components.
 */
void Verify(Workspace& work, Id revision, const Tree& expected) {
    std::vector<std::string> names;
    PUB_OK(revision ? work.At(revision).List("/", names) : work.List("/", names));
    PUB_CHECK(names.size() == expected.size());
    std::size_t index = 0;
    for (const auto& [name, content] : expected) {
        PUB_CHECK(names[index++] == name);
        std::vector<unsigned char> bytes;
        PUB_OK(
            revision ? work.At(revision).ReadFile("/" + name, bytes)
                     : work.ReadFile("/" + name, bytes));
        PUB_CHECK(std::string(bytes.begin(), bytes.end()) == content);
    }
}

/**
 * @brief Create a reusable merge base on main and then explicitly replace it.
 * @param path Isolated scratch volume.
 * @param reverse Reverse the destination and source at the final merge.
 * @param prune Keep only visible heads and indispensable merge bases.
 * @param strict Validate refusal and duplicate publication rules as well.
 */
void Overwrite(const Path& path, bool reverse, bool prune, bool strict) {
    const auto       options = TestOptions();
    WorkspaceFixture session;
    Workspace        work;
    PUB_OK(session.Open(work, path, options, true));
    Id root = 0, left = 0, right = 0, oldTip = 0, newTip = 0;
    PUB_OK(work.WriteFile("/tag", "v0"));
    PUB_OK(work.CreateVersion(root));
    PUB_OK(work.ForkBranch("a"));
    PUB_OK(work.ForkBranch("b"));
    PUB_OK(work.CheckoutBranch("a"));
    PUB_OK(work.WriteFile("/tag", "v1"));
    PUB_OK(work.CreateVersion(left));
    PUB_OK(work.CheckoutBranch("b"));
    PUB_OK(work.WriteFile("/other", "B"));
    PUB_OK(work.CreateVersion(right));
    BranchResult result;
    PUB_OK(work.PublishBranch("a", result));
    PUB_CHECK(result.head_ == left);
    PUB_OK(work.ForkBranch("pre"));
    PUB_OK(work.CheckoutBranch("pre"));
    PUB_OK(work.WriteFile("/old", "old"));
    PUB_OK(work.CreateVersion(oldTip));
    PUB_CHECK(work.PublishBranch("b", result) == Status::CONFLICT);
    if (strict) {
        PUB_CHECK(work.PublishBranch("b", result, {.expected_ = left}) == Status::CONFLICT);
        PUB_CHECK(
            work.PublishBranch("b", result, {.expected_ = root, .force_ = true}) ==
            Status::CONFLICT);
    }
    PUB_OK(work.PublishBranch("b", result, {.expected_ = left, .force_ = true}));
    PUB_CHECK(result.head_ == right && !result.unchanged_);
    PUB_OK(work.ForkBranch("post"));
    PUB_OK(work.CheckoutBranch("post"));
    PUB_OK(work.WriteFile("/new", "new"));
    PUB_OK(work.CreateVersion(newTip));
    PUB_OK(work.Flush());
    PUB_OK(session.Close(work));

    Workspace next;
    PUB_OK(session.Open(next, path, options, false));
    if (strict) {
        for (const auto force : {false, true}) {
            PUB_OK(next.PublishBranch("a", result, {.expected_ = root, .force_ = force}));
            PUB_CHECK(result.unchanged_);
            Branch main;
            PUB_OK(next.GetBranch("main", main));
            PUB_CHECK(main.head_ == right);
        }
        PUB_OK(next.ForkBranch("empty"));
        PUB_CHECK(next.PublishBranch("empty", result) == Status::NOT_FOUND);
        PUB_OK(next.RemoveBranch("empty"));
    }
    PUB_OK(next.RemoveBranch("a"));
    PUB_OK(next.RemoveBranch("b"));
    if (prune) {
        PUB_OK(next.SetRetention(4));
        PUB_CHECK(next.SetRetention(3) == Status::BUSY);
        PUB_OK(next.TriggerGc());
        PUB_OK(next.WaitForGc());
        PUB_OK(next.Compact());
    }
    const auto target   = reverse ? "pre" : "post";
    const auto incoming = reverse ? "post" : "pre";
    PUB_OK(next.CheckoutBranch(target));
    PUB_OK(next.MergeBranch(target, incoming, result));
    const auto                 final = result.head_;
    std::vector<unsigned char> tag;
    PUB_OK(next.At(final).ReadFile("/tag", tag));
    std::printf(
        "%d,%d,%d,%lld,%lld,%s\n",
        reverse,
        prune,
        strict,
        static_cast<long long>(left),
        static_cast<long long>(result.base_),
        std::string(tag.begin(), tag.end()).c_str());
    std::fflush(stdout);
    PUB_CHECK(result.base_ == left);
    PUB_OK(next.MergeBranch(target, incoming, result));
    PUB_CHECK(result.unchanged_ && result.head_ == final);
    PUB_OK(next.Flush());
    PUB_OK(session.Close(next));

    Workspace recovered;
    PUB_OK(session.Open(recovered, path, options, false));
    const std::map<Id, Tree> history{
        {  root,                                                 {{"tag", "v0"}}},
        {  left,                                                 {{"tag", "v1"}}},
        { right,                                 {{"other", "B"}, {"tag", "v0"}}},
        {oldTip,                                 {{"old", "old"}, {"tag", "v1"}}},
        {newTip,                 {{"new", "new"}, {"other", "B"}, {"tag", "v0"}}},
        { final, {{"new", "new"}, {"old", "old"}, {"other", "B"}, {"tag", "v0"}}}
    };
    std::vector<Snapshot> versions;
    PUB_OK(recovered.GetVersions(versions));
    PUB_CHECK(versions.size() == (prune ? 4 : history.size()));
    for (const auto& version : versions) {
        PUB_CHECK(history.contains(version.version_));
        Verify(recovered, version.version_, history.at(version.version_));
    }
    Verify(recovered, 0, history.at(final));
    PUB_OK(recovered.Rollback(right));
    Verify(recovered, 0, history.at(right));
    PUB_OK(recovered.CheckoutBranch(target));
    Verify(recovered, 0, history.at(final));
    PUB_OK(recovered.VerifyStorage());
    PUB_OK(session.Close(recovered));
    for (const auto mode : {Dev::DoctorMode::CHECK, Dev::DoctorMode::RECOVER}) {
        Dev::Doctor       job;
        Dev::DoctorReport report;
        PUB_OK(
            std::getenv("STRATA_TEST_WORKSPACES") ? job.StartVolume(path, nullptr, nullptr, mode)
                                                  : job.Start(path, nullptr, nullptr, mode));
        PUB_OK(job.Wait(&report));
        PUB_CHECK(report.snapshots_ == versions.size() && !report.repaired_roots_);
    }
}

/**
 * @brief Build a pre-publication branch catalog also used by the legacy fixture.
 * @param path New private store.
 */
void Seed(const Path& path) {
    WorkspaceFixture session;
    Workspace        work;
    PUB_OK(session.Open(work, path, TestOptions(), true));
    Id version = 0;
    PUB_OK(work.WriteFile("/tag", "v0"));
    PUB_OK(work.CreateVersion(version));
    PUB_OK(work.ForkBranch("a"));
    PUB_OK(work.ForkBranch("b"));
    PUB_OK(work.CheckoutBranch("a"));
    PUB_OK(work.WriteFile("/tag", "v1"));
    PUB_OK(work.CreateVersion(version));
    PUB_OK(work.CheckoutBranch("b"));
    PUB_OK(work.WriteFile("/other", "B"));
    PUB_OK(work.CreateVersion(version));
    PUB_OK(work.Flush());
    PUB_OK(session.Close(work));
}

/**
 * @brief Publish two divergent branches, reporting progress at six boundaries.
 * @tparam Signal Callback invoked before the next operation.
 * @param path Independent copy of a closed seed.
 * @param signal Report that the preceding operation succeeded.
 */
template <typename Signal>
void PublishPair(const Path& path, const Signal& signal) {
    WorkspaceFixture session;
    Workspace        work;
    BranchResult     result;
    PUB_OK(session.Open(work, path, TestOptions(), false));
    signal(0);
    PUB_OK(work.PublishBranch("a", result));
    PUB_CHECK(!result.unchanged_);
    signal(1);
    PUB_OK(work.Flush());
    signal(2);
    PUB_OK(work.PublishBranch("b", result, {.force_ = true}));
    PUB_CHECK(!result.unchanged_);
    signal(3);
    PUB_OK(work.Flush());
    signal(4);
    PUB_OK(work.TriggerGc());
    PUB_OK(work.WaitForGc());
    signal(5);
    PUB_OK(work.Compact());
    PUB_OK(session.Close(work));
}

/**
 * @brief Reopen twice and verify the head, publication index and every retained tree.
 * @param path Isolated volume.
 * @param stage Last confirmed checkpoint, or six after a clean shutdown.
 * @return Number of complete publications visible to both opens.
 */
int Recovered(const Path& path, int stage) {
    Id  prior     = 0;
    int completed = -1;
    for (int pass = 0; pass < 2; ++pass) {
        WorkspaceFixture session;
        Workspace        work;
        PUB_OK(session.Open(work, path, TestOptions(), false));
        Branch main, a, b;
        PUB_OK(work.GetBranch("main", main));
        PUB_OK(work.GetBranch("a", a));
        PUB_OK(work.GetBranch("b", b));
        std::vector<Snapshot> versions;
        PUB_OK(work.GetVersions(versions));
        PUB_CHECK(
            versions.size() == 3 && versions[0].version_ == b.head_ &&
            versions[1].version_ == a.head_);
        const auto root = versions.back().version_;
        PUB_CHECK(b.active_ && a.base_ == root && b.base_ == root);
        PUB_CHECK(main.head_ == root || main.head_ == a.head_ || main.head_ == b.head_);
        completed = main.head_ == root ? 0 : main.head_ == a.head_ ? 1 : 2;
        PUB_CHECK((stage < 2 || completed >= 1) && (stage < 4 || completed == 2));
        PUB_CHECK((completed == 0) == (main.node_ == root));
        PUB_CHECK((completed >= 1) == (a.generation_ != 0));
        PUB_CHECK((completed == 2) == (b.generation_ != 0));
        PUB_CHECK(!pass || prior == main.node_);
        prior = main.node_;
        Verify(
            work,
            root,
            {
                {"tag", "v0"}
        });
        Verify(
            work,
            a.head_,
            {
                {"tag", "v1"}
        });
        Verify(
            work,
            b.head_,
            {
                {"other",  "B"},
                {  "tag", "v0"}
        });
        Verify(
            work,
            0,
            {
                {"other",  "B"},
                {  "tag", "v0"}
        });
        if (completed) {
            BranchResult retry;
            PUB_OK(work.PublishBranch("a", retry, {.expected_ = root, .force_ = true}));
            PUB_CHECK(retry.unchanged_ && retry.head_ == main.head_);
            PUB_OK(work.GetBranch("main", main));
            PUB_CHECK(main.node_ == prior);
        }
        PUB_OK(work.VerifyStorage());
        PUB_OK(session.Close(work));
    }
    Dev::Doctor       job;
    Dev::DoctorReport report;
    PUB_OK(
        std::getenv("STRATA_TEST_WORKSPACES") ? job.StartVolume(path, nullptr, nullptr)
                                              : job.Start(path, nullptr, nullptr));
    PUB_OK(job.Wait(&report));
    PUB_CHECK(report.snapshots_ == 3 && !report.repaired_roots_);
    return completed;
}

/**
 * @brief Verify same-tree publications, partial pushes, retries and name reuse.
 * @param path Private store in either workspace layout.
 */
void Lifetime(const Path& path) {
    WorkspaceFixture session;
    Workspace        work;
    PUB_OK(session.Open(work, path, TestOptions(), true));
    Id root = 0, first = 0, second = 0, last = 0, scratch = 0;
    PUB_OK(work.WriteFile("/tag", "v0"));
    PUB_OK(work.CreateVersion(root));
    for (const auto name : {"a", "b"}) {
        PUB_OK(work.ForkBranch(name));
        PUB_OK(work.CheckoutBranch(name));
        PUB_OK(work.WriteFile("/tag", "v1"));
        PUB_OK(work.CreateVersion(scratch));
        if (!first) {
            first = scratch;
        }
    }
    BranchResult result;
    Branch       main, a;
    PUB_OK(work.PublishBranch("a", result));
    PUB_OK(work.GetBranch("a", a));
    PUB_OK(work.GetBranch("main", main));
    const auto original = main.node_;
    PUB_CHECK(main.head_ == first && original == a.generation_ && original > first);
    PUB_CHECK(work.PublishBranch("b", result) == Status::CONFLICT);
    PUB_OK(work.PublishBranch("b", result, {.force_ = true}));
    PUB_CHECK(result.unchanged_ && result.head_ == first);

    PUB_OK(work.ForkBranch("child"));
    PUB_OK(work.CheckoutBranch("child"));
    for (const auto value : {"v2", "v1"}) {
        PUB_OK(work.WriteFile("/tag", value));
        PUB_OK(work.CreateVersion(scratch));
    }
    PUB_OK(work.PublishBranch("child", result));
    PUB_CHECK(result.unchanged_ && result.head_ == first);
    PUB_OK(work.GetBranch("main", main));
    PUB_CHECK(main.node_ == original);

    PUB_OK(work.CheckoutBranch("a"));
    PUB_OK(work.WriteFile("/x", "x"));
    PUB_OK(work.CreateVersion(second));
    PUB_OK(work.WriteFile("/y", "y"));
    PUB_OK(work.CreateVersion(last));
    PUB_CHECK(work.PublishBranch("a", result, {.at_ = scratch}) == Status::NOT_FOUND);
    PUB_OK(work.PublishBranch("a", result, {.at_ = second, .expected_source_ = last}));
    PUB_CHECK(result.head_ == second && !result.unchanged_);
    PUB_OK(work.PublishBranch("a", result, {.expected_ = second}));
    PUB_CHECK(result.head_ == last && !result.unchanged_);
    PUB_OK(work.Flush());
    PUB_OK(session.Close(work));

    Workspace next;
    PUB_OK(session.Open(next, path, TestOptions(), false));
    PUB_OK(next.GetBranch("main", main));
    const auto current = main.node_;
    PUB_CHECK(main.head_ == last && current > last);
    PUB_OK(next.GetBranch("a", a));
    PUB_CHECK(a.generation_ == original);
    PUB_CHECK(
        next.PublishBranch("a", result, {.at_ = first, .expected_source_ = second}) ==
        Status::CONFLICT);
    for (auto target : {first, second, last}) {
        PUB_OK(next.PublishBranch("a", result, {.expected_ = root, .at_ = target, .force_ = true}));
        PUB_CHECK(result.unchanged_ && result.head_ == last);
    }

    PUB_OK(next.CheckoutBranch("main"));
    PUB_OK(next.RemoveBranch("a"));
    PUB_CHECK(next.ForkBranch("a") == Status::ALREADY_EXISTS);
    PUB_OK(next.Compact());
    PUB_OK(next.ForkBranch("a"));
    PUB_OK(next.GetBranch("a", a));
    PUB_CHECK(!a.generation_ && a.node_ == current);
    PUB_CHECK(
        next.PublishBranch("a", result, {.expected_ = root, .at_ = first}) == Status::CONFLICT);
    PUB_OK(next.GetBranch("main", main));
    PUB_CHECK(main.node_ == current);
    const Tree image{
        {"tag", "v1"},
        {  "x",  "x"},
        {  "y",  "y"}
    };
    Verify(next, 0, image);
    Verify(next, last, image);
    PUB_OK(next.VerifyStorage());
    PUB_OK(session.Close(next));

    Dev::Doctor job;
    PUB_OK(
        std::getenv("STRATA_TEST_WORKSPACES") ? job.StartVolume(path, nullptr, nullptr)
                                              : job.Start(path, nullptr, nullptr));
    PUB_OK(job.Wait());
}

/**
 * @brief Inject one invalid relationship while preserving physical checksums.
 * @param file Private standalone replica after two publications.
 * @param variant Selected damage pattern.
 */
void BreakPublication(const Path& file, unsigned variant) {
    using namespace XOS::Strata::Detail;
    Database   db;
    int        fresh = 0;
    const auto path  = file.u8string();
    PUB_CHECK(
        db.Open(
            reinterpret_cast<const char*>(path.c_str()),
            RegisterContainer(),
            TestOptions(),
            fresh) &&
        !fresh);
    Row config, main, layer;
    PUB_CHECK(db.Need(Data(Table::CONFIG), config, 22 * 8) && config.Int(21) == 2);
    Backing(db).content_end_ = config.Int(10);
    PUB_CHECK(db.Read(Data(Table::BRANCH, "main"), main));
    const auto offset = main.Value().find('\0', 16);
    PUB_CHECK(offset != View::npos && offset + 17 == main.Value().size());
    const auto child = Field(main.Value(), offset + 1);
    const Data key(Table::PARENTS, child);
    PUB_CHECK(db.Need(key, layer, 32) && layer.Int(3) == child);
    const auto previous = layer.Int(), commit = layer.Int(1);
    const Data index(Table::PUBLICATION, child, commit);
    switch (variant) {
    case 0: db.Erase(index); break;
    case 1: db.Put(index, Data(previous)); break;
    case 2: db.Put(index, Data(child, previous)); break;
    case 3: db.Put(Data(Table::PUBLICATION, previous, commit), Data(child)); break;
    case 4: db.Erase(key); break;
    case 5: db.Put(key, Data(child, commit, child, child)); break;
    case 6: db.Put(key, Data(commit, commit, child, child)); break;
    case 7: db.Put(key, Data(previous, commit, previous, child)); break;
    case 8:
        db.Erase(index);
        db.Put(Data(Table::PUBLICATION, commit, commit), Data(child));
        db.Put(key, Data(previous, commit, child, commit));
        break;
    case 9: db.Put(Data(Table::BRANCH, "main"), Data(commit, main.Int(1), "", child, child)); break;
    case 10:
        db.Erase(index);
        db.Put(Data(Table::PUBLICATION, child, previous), Data(child));
        db.Put(key, Data(commit, previous, child, child));
        break;
    case 11:
        PUB_CHECK(commit > 1 && !db.Read(Data(Table::PARENTS, commit - 1), main));
        db.Put(key, Data(commit - 1, commit, child, child));
        break;
    default: PUB_CHECK(false);
    }
    PUB_CHECK(!db.error_ && db.End(true) == SQLITE_OK);
}

/**
 * @brief Neither inspection nor recovery may silently replace an invalid graph.
 * @param seed Standalone seed after two successful publications.
 */
void RejectDamage(const Path& seed) {
    const auto path  = seed.parent_path() / "damaged";
    const auto bytes = [&] {
        std::ifstream file(path, std::ios::binary);
        PUB_CHECK(file.good());
        return std::string(std::istreambuf_iterator<char>(file), {});
    };
    for (unsigned variant = 0; variant < 12; ++variant) {
        PUB_CHECK(std::filesystem::copy_file(seed, path));
        BreakPublication(path, variant);
        const auto invalid = bytes();
        for (const auto mode : {Dev::DoctorMode::CHECK, Dev::DoctorMode::RECOVER}) {
            Dev::Doctor       job;
            Dev::DoctorReport report;
            PUB_OK(job.Start(path, nullptr, nullptr, mode));
            if (job.Wait(&report) != Status::IO_ERROR) {
                std::fprintf(stderr, "Unexpected Doctor status for damage pattern %u\n", variant);
                PUB_CHECK(false);
            }
            PUB_CHECK(!report.repaired_roots_ && bytes() == invalid);
        }
        PUB_CHECK(std::filesystem::remove(path));
    }
}

#ifdef STRATA_TEST_FORK

/**
 * @brief Stop test-only child writers during upgrade, overwrite, barriers or collection.
 * @param root Private test directory.
 * @param count Number of independent trials.
 */
void Interrupt(const Path& root, int count) {
    const auto seed = root / "seed";
    const auto path = root / "copy";
    Seed(seed);
    std::mt19937 random(121624);
    std::puts("trial,stage,delay_us,publications");
    for (int trial = 0; trial < count; ++trial) {
        const auto stage = trial % 6;
        const auto delay = static_cast<unsigned>(random() % (trial % 4 < 2 ? 400 : 4000));
        PUB_CHECK(std::filesystem::copy_file(seed, path));
        int ready[2];
        PUB_CHECK(pipe(ready) == 0);
        const auto child = fork();
        PUB_CHECK(child >= 0);
        if (!child) {
            close(ready[0]);
            PublishPair(path, [&](int current) {
                if (current == stage) {
                    PUB_CHECK(write(ready[1], "x", 1) == 1);
                }
            });
            sleep(45);
            _exit(9);
        }
        close(ready[1]);
        pollfd     event{ready[0], POLLIN, 0};
        char       marker   = 0;
        const bool notified = poll(&event, 1, 30000) == 1 && read(ready[0], &marker, 1) == 1;
        close(ready[0]);
        usleep(delay);
        const auto killed = kill(child, SIGKILL);
        int        status = 0;
        PUB_CHECK(waitpid(child, &status, 0) == child);
        PUB_CHECK(
            notified && marker == 'x' && !killed && WIFSIGNALED(status) &&
            WTERMSIG(status) == SIGKILL);
        const auto complete = Recovered(path, stage);
        PUB_CHECK(std::filesystem::remove(path));
        std::printf("%d,%d,%u,%d\n", trial, stage, delay, complete);
        std::fflush(stdout);
    }
}

#endif

}

/**
 * @brief Run the publication matrix in fresh stores.
 * @param argc Number of arguments.
 * @param argv Optional interrupt count or path to the old-format seed.
 * @return Zero after successful validation.
 */
int main(int argc, char** argv) {
    const auto root = std::filesystem::temp_directory_path() /
                      ("strata-publications-" + std::to_string(std::random_device{}()));
    PUB_CHECK(std::filesystem::create_directory(root));
#ifdef STRATA_TEST_FORK
    if (argc == 3 && std::string_view(argv[1]) == "interrupt") {
        const auto count = std::atoi(argv[2]);
        PUB_CHECK(count > 0 && count <= 100000);
        Interrupt(root, count);
        PUB_CHECK(std::filesystem::remove_all(root) > 0);
        return 0;
    }
#endif
    const auto seed = root / "format";
    if (argc == 3 && std::string_view(argv[1]) == "legacy") {
        PUB_CHECK(std::filesystem::copy_file(argv[2], seed));
    } else {
        PUB_CHECK(argc == 1);
        Seed(seed);
    }
    PUB_CHECK(Recovered(seed, 0) == 0);
    PublishPair(seed, [](int) {});
    PUB_CHECK(Recovered(seed, 6) == 2);
    Lifetime(root / "lifetime");
    if (!std::getenv("STRATA_TEST_WORKSPACES")) {
        RejectDamage(seed);
    }
    std::puts("reverse,pruned,strict,expected_base,actual_base,tag");
    for (int mask = 0; mask < 8; ++mask) {
        Overwrite(root / std::to_string(mask), mask & 1, mask & 2, mask & 4);
    }
    PUB_CHECK(std::filesystem::remove_all(root) > 0);
    return 0;
}
