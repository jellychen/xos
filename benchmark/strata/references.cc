/**
 * @file references.cc
 * @brief Distinguish two publications of one commit and guard concurrent branch updates.
 */

#include "backend.h"
#include "workspace-fixture.h"

#include "../../components/strata/fs/dev.doctor.h"

#include <array>
#include <barrier>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <random>
#include <thread>

#ifdef STRATA_TEST_FORK
#include "publication-witness.h"
#include "receipt-io.h"
#include "../../components/strata/fs/database/storage.h"

#include <unistd.h>
#endif

namespace {

using namespace XOS::Strata;
using Dev::Status;
using Dev::Workspace;
using Id   = std::int64_t;
using Path = std::filesystem::path;

/**
 * @brief Abort the private fixture on an unexpected return or tree.
 * @param value Expected condition.
 * @param line Check site in this file.
 */
void Require(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "Reference assertion at %d, errno %d\n", line, errno);
        std::abort();
    }
}

#define REF_CHECK(value) Require((value), __LINE__)
#define REF_OK(status) REF_CHECK((status) == Status::SUCCESS)

/**
 * @brief Capture a single independent text mutation.
 * @param work Current workspace.
 * @param name Absolute file name.
 * @param bytes New content.
 * @return New retained snapshot id.
 */
Id Write(Workspace& work, const char* name, std::string_view bytes) {
    REF_OK(work.WriteFile(name, bytes));
    Id version = 0;
    REF_OK(work.CreateVersion(version));
    return version;
}

/**
 * @brief Read a branch with both its graph and tree identities.
 * @param work Current workspace.
 * @param name Exact reference.
 * @return Valid branch head.
 */
Branch Head(Workspace& work, const char* name) {
    Branch value;
    REF_OK(work.GetBranch(name, value));
    REF_CHECK(value.node_ >= value.head_ && value.head_ > 0);
    return value;
}

/**
 * @brief Check all names and bytes against an independently constructed flat image.
 * @param work Open test workspace.
 * @param version File version or zero for the checked-out tree.
 * @param expected Lexically sorted payloads without leading slashes.
 */
void Verify(Workspace& work, Id version, const std::map<std::string, std::string>& expected) {
    std::vector<std::string> names;
    REF_OK(version ? work.At(version).List("/", names) : work.List("/", names));
    REF_CHECK(names.size() == expected.size());
    std::size_t i = 0;
    for (const auto& [name, content] : expected) {
        REF_CHECK(names[i++] == name);
        std::vector<unsigned char> data;
        REF_OK(
            version ? work.At(version).ReadFile("/" + name, data)
                    : work.ReadFile("/" + name, data));
        REF_CHECK(std::string(data.begin(), data.end()) == content);
    }
}

/**
 * @brief Run a fresh offline graph and data check after closing the last writer.
 * @param path Standalone workspace or whole volume.
 * @param shared True to inspect the outer catalogue as well.
 */
void Inspect(const Path& path, bool shared) {
    if (TestOptions().metadata_backend_ != MetadataBackend::LOG) {
        return;
    }
    Dev::Doctor job;
    REF_OK(shared ? job.StartVolume(path, nullptr, nullptr) : job.Start(path, nullptr, nullptr));
    REF_OK(job.Wait());
}

/**
 * @brief Exercise the same caller-visible transitions as the LayerFS CLI.
 * @param path Fresh private volume.
 */
void Compare(const Path& path) {
    WorkspaceFixture session;
    Workspace        work;
    REF_OK(session.Open(work, path, TestOptions(), true));
    const auto root = Write(work, "/tag", "v0");
    REF_OK(work.ForkBranch("a"));
    REF_OK(work.ForkBranch("b"));
    REF_OK(work.CheckoutBranch("a"));
    const auto a = Write(work, "/tag", "v1");
    REF_OK(work.ForkBranch("copy", "a"));
    REF_OK(work.CheckoutBranch("b"));
    const auto   b = Write(work, "/other", "B");
    BranchResult result;
    REF_OK(work.PublishBranch("a", result));
    const auto first = Head(work, "main");
    REF_CHECK(result.head_ == a && result.publication_ == first.node_);
    REF_OK(work.PublishBranch("copy", result));
    REF_CHECK(
        result.unchanged_ && result.node_ == first.node_ && result.publication_ == first.node_);
    REF_OK(work.PublishBranch("b", result, {.force_ = true}));
    const auto second = Head(work, "main");
    REF_OK(work.PublishBranch("copy", result, {.force_ = true}));
    const auto third = Head(work, "main");
    REF_CHECK(first.head_ == a && second.head_ == b && third.head_ == a);
    REF_CHECK(first.node_ < second.node_ && second.node_ < third.node_);
    const auto next = Write(work, "/c", "C");
    REF_OK(work.Flush());
    REF_OK(session.Close(work));

    Workspace run;
    REF_OK(session.Open(run, path, TestOptions(), false));
    const auto fromA = run.ForkBranch("historical", "main", first.node_);
    REF_OK(fromA);
    const auto old = Head(run, "historical");
    REF_CHECK(old.head_ == a && old.node_ == first.node_);
    REF_CHECK(run.ForkBranch("unrelated", "a", first.node_) == Status::NOT_FOUND);
    REF_CHECK(run.ForkBranch("future", "historical", third.node_) == Status::NOT_FOUND);
    REF_CHECK(run.ForkBranch("main") == Status::INVALID_ARGUMENT);
    REF_CHECK(
        run.PublishBranch("historical", result, {.at_ = first.node_}) == Status::INVALID_ARGUMENT);
    REF_CHECK(run.PublishBranch("historical", result, {.at_ = a}) == Status::CONFLICT);
    const auto self   = run.MergeBranch("b", "b", result, {.into_ = "bad"});
    const auto target = run.MergeBranch("a", "b", result, {.into_ = "main"});
    REF_CHECK(self == Status::INVALID_ARGUMENT && target == Status::INVALID_ARGUMENT);
    REF_CHECK(run.MergeBranch("b", "b", result) == Status::INVALID_ARGUMENT);
    Branch untouched;
    REF_CHECK(run.GetBranch("bad", untouched) == Status::NOT_FOUND);
    REF_OK(run.ForkBranch("current"));
    REF_OK(run.MergeBranch("current", "a", result, {.into_ = "clone"}));
    const auto created = !result.unchanged_ && result.fast_forward_;
    REF_CHECK(created && Head(run, "clone").node_ == third.node_);
    REF_OK(run.MergeBranch("current", "historical", result));
    REF_CHECK(
        result.unchanged_ && result.base_ == a && result.base_node_ == first.node_ &&
        result.node_ == third.node_ && !result.publication_);
    REF_OK(run.MergeBranch("historical", "current", result));
    REF_CHECK(
        result.fast_forward_ && result.previous_node_ == first.node_ &&
        result.source_node_ == third.node_ && result.node_ == third.node_ &&
        result.previous_ == result.head_);
    REF_CHECK(
        run.MergeBranch("historical", "b", result, {.expected_node_ = old.node_}) ==
        Status::CONFLICT);
    REF_CHECK(
        run.MergeBranch(
            "current",
            "historical",
            result,
            {.into_ = "bad", .expected_source_node_ = old.node_}) == Status::CONFLICT);
    REF_CHECK(run.GetBranch("bad", untouched) == Status::NOT_FOUND);
    REF_CHECK(
        run.MergeBranch("current", "historical", result, {.expected_node_ = -1}) ==
        Status::INVALID_ARGUMENT);
    REF_CHECK(
        run.PublishBranch("a", result, {.expected_source_node_ = -1}) == Status::INVALID_ARGUMENT);

    /*
     * The same readable tree is visible at L1 and L3. Neither a stale
     * main observation nor a stale source may authorize a fresh commit.
     */
    REF_CHECK(
        run.PublishBranch("b", result, BranchOptions::AtHeads({}, Head(run, "b"))) ==
        Status::INVALID_ARGUMENT);
    REF_CHECK(
        run.MergeBranch("current", "a", result, BranchOptions::AtHeads(third, {})) ==
        Status::INVALID_ARGUMENT);
    auto stale   = BranchOptions::AtHeads(first, Head(run, "b"));
    stale.force_ = true;
    REF_CHECK(run.PublishBranch("b", result, stale) == Status::CONFLICT);
    REF_CHECK(result.head_ == a && result.node_ == third.node_ && !result.publication_);
    REF_CHECK(
        run.PublishBranch("b", result, {.expected_ = first.node_, .force_ = true}) ==
        Status::CONFLICT);
    REF_CHECK(
        run.PublishBranch("b", result, {.force_ = true, .expected_source_node_ = b}) ==
        Status::CONFLICT);
    REF_CHECK(Head(run, "main").node_ == third.node_);
    REF_OK(run.CheckoutBranch("main"));
    REF_OK(run.Rollback(root));
    const auto predicate =
        run.PublishBranch("b", result, {.expected_ = third.node_, .force_ = true});
    const bool accepted = predicate == Status::SUCCESS && result.head_ == next;
    const auto last     = Head(run, "main");
    REF_CHECK(
        accepted && result.node_ == last.node_ && result.publication_ == last.node_ &&
        last.node_ > third.node_ && !last.active_);
    const std::map<std::string, std::string> initial{
        {"tag", "v0"}
    },
        left{{"tag", "v1"}}, right{{"other", "B"}, {"tag", "v0"}},
        final{{"c", "C"}, {"other", "B"}, {"tag", "v0"}};
    Verify(run, 0, initial);
    Verify(run, root, initial);
    Verify(run, a, left);
    Verify(run, b, right);
    Verify(run, next, final);
    REF_OK(run.CheckoutBranch("main"));
    Verify(run, 0, final);
    REF_OK(run.Flush());
    REF_OK(session.Close(run));

    Workspace reopened;
    REF_OK(session.Open(reopened, path, TestOptions(), false));
    const auto retry = [&](const char* name, Id source, Id original) {
        REF_OK(reopened.PublishBranch(
            name, result, {.at_ = source, .force_ = true, .expected_node_ = first.node_}));
        REF_CHECK(
            result.unchanged_ && result.head_ == next && result.node_ == last.node_ &&
            result.publication_ == original && Head(reopened, "main").node_ == last.node_);
    };
    retry("a", a, first.node_);
    retry("b", b, second.node_);
    retry("copy", a, third.node_);
    retry("b", next, last.node_);

    /*
     * The third layer still contains the second publication in its
     * ancestry. Branch b needs B as its base against those references.
     */
    REF_CHECK(reopened.SetRetention(3) == Status::BUSY);
    Verify(reopened, b, right);
    for (const auto name : {"historical", "current", "clone"}) {
        REF_OK(reopened.RemoveBranch(name));
    }
    REF_OK(reopened.SetRetention(3));
    REF_OK(reopened.TriggerGc());
    REF_OK(reopened.WaitForGc());
    REF_OK(reopened.Compact());
    REF_CHECK(reopened.ForkBranch("expired", "main", second.node_) == Status::NOT_FOUND);
    REF_OK(reopened.ForkBranch("kept", "main", first.node_));
    REF_CHECK(Head(reopened, "kept").node_ == first.node_);
    retry("a", a, first.node_);
    Verify(reopened, root, initial);
    Verify(reopened, a, left);
    Verify(reopened, next, final);
    Verify(reopened, 0, final);
    REF_OK(reopened.VerifyStorage());
    REF_OK(session.Close(reopened));
    Inspect(path, std::getenv("STRATA_TEST_WORKSPACES") != nullptr);
    std::puts(
        "root,a,b,first,second,third,fork_at_layer,refuse_self,refuse_into_main,created_clone,"
        "exact_publish");
    std::printf(
        "%lld,%lld,%lld,%lld,%lld,%lld,%d,%d,%d,%d,%d\n",
        static_cast<long long>(root),
        static_cast<long long>(a),
        static_cast<long long>(b),
        static_cast<long long>(first.node_),
        static_cast<long long>(second.node_),
        static_cast<long long>(third.node_),
        fromA == Status::SUCCESS,
        self == Status::INVALID_ARGUMENT,
        target == Status::INVALID_ARGUMENT,
        created,
        accepted);
}

/**
 * @brief Independent record of the two seed snapshots and every branch write.
 */
struct Model {
    /**
     * @brief Workspace-specific bytes disambiguate matching ids across the volume.
     */
    std::string name_;

    /**
     * @brief Expected complete file contents, keyed by the returned version.
     */
    std::map<Id, std::string> versions_;

    /**
     * @brief Versions in creation order and winning publication for each round.
     */
    std::vector<Id> order_, receipts_;

    /**
     * @brief Last selected main version after all contenders completed.
     */
    Id head_ = 0;

    /**
     * @brief Number of historical payload bytes verified after reopens.
     */
    std::uint64_t verified_ = 0;
};

/**
 * @brief Create deterministic binary content on both sides of a page boundary.
 * @param model Expected contents for this workspace.
 * @param work Active branch.
 * @param serial Unique mutation ordinal.
 * @return Captured version.
 */
Id Save(Model& model, Workspace& work, int serial) {
    std::string data = model.name_ + "/" + std::to_string(serial);
    data.push_back('\0');
    std::mt19937 random(713245 + serial);
    const auto   size = serial % 47 == 0 ? 65537 : 32 + random() % 2000;
    while (data.size() < size) {
        data.push_back(static_cast<char>(random() & 255));
    }
    REF_OK(work.WriteFile("/payload", data));
    Id id = 0;
    REF_OK(work.CreateVersion(id));
    REF_CHECK(model.versions_.emplace(id, std::move(data)).second);
    model.order_.push_back(id);
    return id;
}

/**
 * @brief Verify a requested immutable tree, or the current view when detached.
 * @param model Independent content reference for all successful snapshots.
 * @param work Active workspace.
 * @param id Expected visible snapshot.
 * @param live Inspect the current checkout rather than a historical snapshot.
 */
void CheckImage(const Model& model, Workspace& work, Id id, bool live = false) {
    const auto found = model.versions_.find(id);
    REF_CHECK(found != model.versions_.end());
    Verify(
        work,
        live ? 0 : id,
        {
            {"payload", found->second}
    });
}

/**
 * @brief Race three contenders, each with a duplicate retry against the same main.
 * @param model Independent workspace reference.
 * @param work Open child of a shared volume.
 * @param rounds Number of independent races with new payloads.
 */
void Contend(Model& model, Workspace& work, int rounds) {
    const std::array<std::string, 3> names{"left", "middle", "right"};
    REF_OK(work.SetRetention(3 * rounds + 2));
    Save(model, work, 0);
    model.head_ = Save(model, work, 1);
    for (const auto& name : names) {
        REF_OK(work.ForkBranch(name));
    }

    for (int round = 0; round < rounds; ++round) {
        const auto original = Head(work, "main");
        REF_CHECK(original.head_ == model.head_);
        std::array<Id, 3>            versions{};
        std::array<BranchOptions, 3> guards;
        for (int i = 0; i < 3; ++i) {
            REF_OK(work.CheckoutBranch(names[i]));
            versions[i]      = Save(model, work, 3 * round + 2 + i);
            guards[i]        = BranchOptions::AtHeads(original, Head(work, names[i].c_str()));
            guards[i].force_ = true;
        }
        REF_OK(work.CheckoutBranch("main"));
        std::array<BranchResult, 6> results;
        std::array<Status, 6>       status{};
        std::array<std::thread, 6>  workers;
        std::barrier                ready(7);
        for (int i = 0; i < 6; ++i) {
            workers[i] = std::thread([&, i] {
                ready.arrive_and_wait();
                status[i] = work.PublishBranch(names[i % 3], results[i], guards[i % 3]);
            });
        }
        ready.arrive_and_wait();
        if (round % 7 == 0) {
            REF_OK(work.TriggerGc());
        }
        const auto observed = Head(work, "main");
        CheckImage(model, work, observed.head_);
        for (auto& worker : workers) {
            worker.join();
        }
        if (round % 7 == 0) {
            REF_OK(work.WaitForGc());
        }

        const auto after = Head(work, "main");
        REF_CHECK(after.active_ && after.node_ > original.node_ && after.head_ != original.head_);
        REF_CHECK(
            (observed.node_ == original.node_ && observed.head_ == original.head_) ||
            (observed.node_ == after.node_ && observed.head_ == after.head_));
        unsigned committed = 0, replayed = 0, refused = 0;
        for (int i = 0; i < 6; ++i) {
            const auto& reply = results[i];
            REF_CHECK(
                reply.source_node_ == versions[i % 3] && reply.head_ == after.head_ &&
                reply.node_ == after.node_);
            if (status[i] == Status::SUCCESS) {
                REF_CHECK(reply.publication_ == after.node_ && reply.source_ == after.head_);
                if (reply.unchanged_) {
                    ++replayed;
                    REF_CHECK(reply.previous_node_ == after.node_);
                } else {
                    ++committed;
                    REF_CHECK(reply.previous_node_ == original.node_);
                }
            } else {
                ++refused;
                REF_CHECK(
                    status[i] == Status::CONFLICT && !reply.publication_ &&
                    reply.previous_node_ == after.node_ && reply.source_ != after.head_);
            }
        }
        REF_CHECK(committed == 1 && replayed == 1 && refused == 4);
        model.receipts_.push_back(after.node_);
        model.head_ = after.head_;
        CheckImage(model, work, after.head_, true);

        if (round % 11 == 0) {
            const auto prior = model.order_[(round * 127u + 1) % model.order_.size()];
            REF_OK(work.Rollback(prior));
            CheckImage(model, work, prior, true);
            REF_OK(work.CheckoutBranch("main"));
            CheckImage(model, work, model.head_, true);
        }
        if (round % 32 == 31) {
            REF_OK(work.Flush());
        }
    }
    REF_OK(work.Flush());
    REF_OK(work.Shutdown());
}

/**
 * @brief Reopen every child, check all retained data and optionally prune before closing.
 * @param volume Open shared volume.
 * @param model Expected branch history.
 * @param prune Verify every original snapshot first, then shrink and collect.
 */
void Audit(Dev::WorkspaceVolume& volume, Model& model, bool prune) {
    Workspace work;
    REF_OK(work.Open(volume, model.name_, TestOptions()));
    const auto main = Head(work, "main");
    REF_CHECK(main.head_ == model.head_ && main.node_ == model.receipts_.back());
    CheckImage(model, work, model.head_, true);
    std::vector<Snapshot> versions;
    REF_OK(work.GetVersions(versions));
    REF_CHECK(versions.size() == (prune ? model.versions_.size() : 6));
    Id previous = 0;
    for (const auto& item : versions) {
        REF_CHECK(!previous || item.version_ < previous);
        previous = item.version_;
        CheckImage(model, work, item.version_);
        model.verified_ += model.versions_.at(item.version_).size();
    }
    if (prune) {
        REF_OK(work.SetRetention(6));
        REF_OK(work.TriggerGc());
        REF_OK(work.WaitForGc());
        REF_OK(work.Compact());
    }
    REF_OK(work.VerifyStorage());
    REF_OK(work.Shutdown());
}

/**
 * @brief Launch isolated branch histories in multiple children of the same physical volume.
 * @param path Private volume.
 * @param rounds Independent races per workspace.
 * @param count Number of simultaneous children with identical file and branch names.
 */
void Race(const Path& path, int rounds, int count) {
    Dev::WorkspaceVolume volume;
    REF_OK(volume.Open(path));
    std::vector<Model>       models(count);
    std::vector<std::thread> tasks;
    for (int i = 0; i < count; ++i) {
        auto& model = models[i];
        model.name_ = "workspace-" + std::to_string(i);
        tasks.emplace_back([&volume, &model, rounds] {
            Workspace child;
            REF_OK(child.Create(volume, model.name_, TestOptions()));
            Contend(model, child, rounds);
        });
    }
    for (auto& task : tasks) {
        task.join();
    }
    REF_OK(volume.Shutdown());
    Inspect(path, true);
    for (bool prune : {true, false}) {
        REF_OK(volume.Open(path));
        for (auto& model : models) {
            Audit(volume, model, prune);
        }
        REF_OK(volume.Shutdown());
        Inspect(path, true);
    }
    std::puts(
        "workspace,rounds,versions,committed,retried,refused,head,node,retained,verified_bytes");
    for (const auto& model : models) {
        std::printf(
            "%s,%d,%zu,%d,%d,%d,%lld,%lld,6,%llu\n",
            model.name_.c_str(),
            rounds,
            model.versions_.size(),
            rounds,
            rounds,
            4 * rounds,
            static_cast<long long>(model.head_),
            static_cast<long long>(model.receipts_.back()),
            static_cast<unsigned long long>(model.verified_));
    }
}

#ifdef STRATA_TEST_FORK

/**
 * @brief Build the exact expected text independently of the line merge implementation.
 * @param job Only the merge job needs three pages of nonuniform text.
 * @param left Apply the first-line edit.
 * @param right Apply the last-line edit.
 * @return Complete deterministic file including untouched interior lines.
 */
std::string Tag(std::string_view job, bool left, bool right) {
    std::string bytes = left ? "v1" : "v0";
    if (job == "merge") {
        bytes.reserve(150000);
        bytes.push_back('\n');
        std::mt19937 random(12162026);
        for (int line = 0; line < 768; ++line) {
            for (int column = 0; column < 191; ++column) {
                bytes.push_back(static_cast<char>('a' + random() % 26));
            }
            bytes.push_back('\n');
        }
        bytes.append(right ? "E1\n" : "E0\n");
    }
    return bytes;
}

/**
 * @brief Prepare a confirmed reference state before the selected transaction.
 * @param path New private test file.
 * @param job Operation to interrupt after restarting.
 * @return Known file and publication identities.
 */
Detail::PublicationWitness Prepare(const Path& path, std::string_view job) {
    Detail::PublicationWitness ids;
    WorkspaceFixture           session;
    Workspace                  work;
    REF_CHECK(!std::filesystem::exists(path));
    REF_OK(session.Open(work, path, TestOptions(), true));
    ids.root_ = Write(work, "/tag", Tag(job, false, false));
    REF_OK(work.ForkBranch("a"));
    REF_OK(work.ForkBranch("b"));
    REF_OK(work.CheckoutBranch("a"));
    ids.a_ = Write(work, "/tag", Tag(job, true, false));
    REF_OK(work.ForkBranch("copy", "a"));
    REF_OK(work.CheckoutBranch("b"));
    ids.b_ = Write(work, "/other", "B");
    BranchResult report;
    REF_OK(work.PublishBranch("a", report));
    ids.first_ = report.node_;
    REF_OK(work.ForkBranch("history"));
    REF_OK(work.PublishBranch("b", report, {.force_ = true}));
    ids.second_ = report.node_;
    if (job == "merge") {
        REF_OK(work.WriteFile("/tag", Tag(job, false, true)));
    }
    ids.c_ = Write(work, "/c", "C");
    REF_OK(work.CheckoutBranch("main"));
    if (job != "republish") {
        REF_OK(work.PublishBranch("copy", report, {.force_ = true}));
        ids.third_ = report.node_;
    }
    if (job != "republish" && job != "forward") {
        REF_OK(work.MergeBranch("history", "main", report));
        REF_CHECK(report.node_ == ids.third_ && report.previous_node_ == ids.first_);
        if (job != "replace") {
            REF_OK(work.PublishBranch("b", report, {.force_ = true, .expected_node_ = ids.third_}));
            ids.fourth_ = report.node_;
        }
    }
    if (job == "trim" || job == "compact") {
        REF_OK(work.RemoveBranch("history"));
        if (job == "compact") {
            REF_OK(work.SetRetention(3));
            REF_OK(work.TriggerGc());
            REF_OK(work.WaitForGc());
        }
    }
    REF_OK(work.Flush());
    REF_OK(session.Close(work));
    return ids;
}

/**
 * @brief Pause at a selected native event or report the trace after the explicit barrier.
 * @param path Isolated copy of a confirmed test image.
 * @param ids Expected identifiers recorded before the test process started.
 * @param job Single mutation to perform.
 */
void MutateCopy(const Path& path, const Detail::PublicationWitness& ids, std::string_view job) {
    ReceiptInstall(StrataVfs());
    WorkspaceFixture session;
    Workspace        work;
    REF_OK(session.Open(work, path, TestOptions(), false));
    BranchResult report;
    ReceiptArm();
    if (job == "republish") {
        REF_OK(work.PublishBranch("copy", report, {.force_ = true, .expected_node_ = ids.second_}));
    } else if (job == "forward") {
        REF_OK(work.MergeBranch(
            "history",
            "main",
            report,
            {.expected_node_ = ids.first_, .expected_source_node_ = ids.third_}));
    } else if (job == "replace") {
        REF_CHECK(
            work.PublishBranch("b", report, {.force_ = true, .expected_node_ = ids.first_}) ==
            Status::CONFLICT);
        REF_OK(work.PublishBranch("b", report, {.force_ = true, .expected_node_ = ids.third_}));
    } else if (job == "merge") {
        REF_OK(work.MergeBranch(
            "b", "a", report, {.expected_node_ = ids.c_, .expected_source_node_ = ids.a_}));
        REF_CHECK(
            report.node_ > ids.fourth_ && report.head_ == report.node_ &&
            report.base_ == ids.root_);
    } else if (job == "rollback") {
        REF_OK(work.Rollback(ids.root_));
    } else if (job == "trim") {
        REF_OK(work.SetRetention(3));
    } else {
        REF_CHECK(job == "compact");
        REF_OK(work.Compact());
    }
    REF_OK(work.Flush());
    ReceiptReport();
    for (;;) {
        pause();
    }
}

/**
 * @brief Reject every recovery outcome except an intact old or new transaction.
 * @param path Interrupted test volume.
 * @param ids Confirmed pre-operation reference state.
 * @param job Interrupted operation.
 * @return True for the complete new state. Compaction preserves every logical observation.
 */
bool Recovered(const Path& path, const Detail::PublicationWitness& ids, std::string_view job) {
    WorkspaceFixture session;
    Workspace        work;
    REF_OK(session.Open(work, path, TestOptions(), false));
    const auto main = Head(work, "main"), a = Head(work, "a"), b = Head(work, "b"),
               copy = Head(work, "copy");
    REF_CHECK(a.head_ == ids.a_ && a.node_ == ids.a_ && a.generation_ == ids.first_);
    const bool merged = job == "merge" && b.head_ > ids.fourth_;
    REF_CHECK((merged || b.head_ == ids.c_) && b.node_ == b.head_ && b.generation_ == ids.second_);
    REF_CHECK(copy.head_ == ids.a_ && copy.node_ == ids.a_);
    REF_CHECK(!a.active_ && !b.active_ && !copy.active_);
    std::vector<Snapshot> versions;
    REF_OK(work.GetVersions(versions));
    const bool      trimmed = job == "compact" || (job == "trim" && versions.size() == 3);
    std::vector<Id> expected;
    if (merged) {
        expected.push_back(b.head_);
    }
    expected.push_back(ids.c_);
    if (!trimmed) {
        expected.push_back(ids.b_);
    }
    expected.push_back(ids.a_);
    expected.push_back(ids.root_);
    REF_CHECK(versions.size() == expected.size());
    using Tree = std::map<std::string, std::string>;
    std::map<Id, Tree> trees{
        {ids.root_,                            {{"tag", Tag(job, false, false)}}},
        {   ids.a_,                             {{"tag", Tag(job, true, false)}}},
        {   ids.b_,            {{"other", "B"}, {"tag", Tag(job, false, false)}}},
        {   ids.c_, {{"c", "C"}, {"other", "B"}, {"tag", Tag(job, false, true)}}}
    };
    if (merged) {
        trees.emplace(
            b.head_,
            Tree{
                {"c", "C"},
                {"other", "B"},
                {"tag", Tag(job, true, true)}
        });
    }
    for (std::size_t i = 0; i < expected.size(); ++i) {
        REF_CHECK(versions[i].version_ == expected[i]);
        Verify(work, expected[i], trees.at(expected[i]));
    }
    Id retention = 0;
    REF_OK(work.GetRetention(retention));
    REF_CHECK(retention == (trimmed ? 3 : TestOptions().retention_));

    const auto third = job == "republish" ? copy.generation_ : ids.third_;
    REF_CHECK(copy.generation_ == third && (!third || third > ids.second_));
    const auto fourth = job == "replace" && main.node_ != third ? main.node_ : ids.fourth_;
    const auto active = fourth ? fourth : third ? third : ids.second_;
    REF_CHECK(main.node_ == active && main.head_ == (fourth ? ids.c_ : third ? ids.a_ : ids.b_));
    REF_CHECK(!fourth || fourth > third);
    REF_CHECK(main.active_ || job == "rollback");
    Verify(work, 0, trees.at(main.active_ ? main.head_ : ids.root_));
    Branch history;
    if (job == "compact" || job == "trim") {
        REF_CHECK(work.GetBranch("history", history) == Status::NOT_FOUND);
    } else {
        REF_OK(work.GetBranch("history", history));
        REF_CHECK(!history.active_ && history.head_ == ids.a_);
        REF_CHECK(history.node_ == ids.first_ || (third && history.node_ == third));
        if (job != "forward") {
            REF_CHECK(history.node_ == (job == "republish" ? ids.first_ : third));
        }
    }
    const auto retry = [&](const char* name, Id commit, Id layer) {
        BranchResult report;
        REF_OK(work.PublishBranch(
            name, report, {.at_ = commit, .force_ = true, .expected_node_ = ids.first_}));
        REF_CHECK(report.unchanged_ && report.publication_ == layer && report.node_ == active);
    };
    retry("a", ids.a_, ids.first_);
    if (!trimmed) {
        retry("b", ids.b_, ids.second_);
    }
    if (third) {
        retry("copy", ids.a_, third);
    }
    if (fourth) {
        retry("b", ids.c_, fourth);
    }
    REF_CHECK(Head(work, "main").node_ == active);
    REF_OK(work.VerifyStorage());
    REF_OK(session.Close(work));
    return merged || (job == "republish" && third) ||
           (job == "forward" && history.node_ == third) || (job == "replace" && fourth) ||
           (job == "rollback" && !main.active_) || (job == "trim" && trimmed);
}

/**
 * @brief Service only a controller-created test directory with a separate witness.
 * @param mode Prepare, interrupt or verify.
 * @param job Selected mutation.
 */
void Fault(std::string_view mode, std::string_view job) {
    const Path path    = "data";
    const Path witness = "expected";
    if (mode == "prepare") {
        REF_CHECK(!std::filesystem::exists(witness));
        const auto    ids = Prepare(path, job);
        std::ofstream out(witness, std::ios::binary);
        out.write(reinterpret_cast<const char*>(&ids), sizeof(ids));
        out.close();
        REF_CHECK(out.good());
        return;
    }
    Detail::PublicationWitness ids;
    std::ifstream              input(witness, std::ios::binary);
    REF_CHECK(input.read(reinterpret_cast<char*>(&ids), sizeof(ids)).good());
    REF_CHECK(
        ids.root_ > 0 && ids.root_ < ids.a_ && ids.a_ < ids.b_ && ids.b_ < ids.first_ &&
        ids.first_ < ids.second_ && ids.second_ < ids.c_);
    if (mode == "write") {
        MutateCopy(path, ids, job);
    }
    REF_CHECK(mode == "verify");
    const bool state = Recovered(path, ids, job);
    REF_CHECK(state == Recovered(path, ids, job));
    Inspect(path, std::getenv("STRATA_TEST_WORKSPACES") != nullptr);
    std::puts(state ? "new" : "old");
}

#endif

}

/**
 * @brief Run in a new folder without modifying any real workspace.
 * @param argc Argument count.
 * @param argv Optional race count and workspace count, or fault test command and operation.
 * @return Zero on success.
 */
int main(int argc, char** argv) {
#ifdef STRATA_TEST_FORK
    if (argc == 4 && std::string_view(argv[1]) == "fault") {
        Fault(argv[2], argv[3]);
        return 0;
    }
#endif
    const auto root = std::filesystem::temp_directory_path() /
                      ("strata-references-" + std::to_string(std::random_device{}()));
    REF_CHECK(std::filesystem::create_directory(root));
    if (argc == 4 && std::string_view(argv[1]) == "race") {
        const int rounds = std::atoi(argv[2]), count = std::atoi(argv[3]);
        REF_CHECK(rounds >= 2 && rounds <= 4096 && count > 0 && count <= 8);
        Race(root / "race", rounds, count);
    } else {
        REF_CHECK(argc == 1);
        Compare(root / "history");
    }
    REF_CHECK(std::filesystem::remove_all(root) > 0);
    return 0;
}
