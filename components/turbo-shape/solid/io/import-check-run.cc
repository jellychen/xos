/**
 * @file import-check-run.cc
 * @brief Checks immutable imported bodies without exposing incomplete diagnostics.
 * @details C++20 adaptation of SolidCraft STEP imports. See solid/NOTICE.
 */

#include "import-check-run.h"

#include "geometry.h"
#include "solid/execution.h"

#include <atomic>
#include <chrono>
#include <thread>
#include <utility>

namespace XOS::TS::Solid {
namespace {

/**
 * @brief Shares a completed result with no diagnostics.
 * @return An immutable non-null empty list.
 */
ImportCheckRun::Result EmptyIssues() {
    static const auto empty = std::make_shared<const std::vector<ImportIssue>>();
    return empty;
}

/**
 * @brief Inspects independent definitions once and publishes failures in source order.
 * @param status Whole-document import outcome.
 * @param bodies Immutable geometry snapshots retained until validation completes.
 * @param assembly Product names and body references captured with the bodies.
 * @return All findings, or null on cancellation.
 */
ImportCheckRun::Result
InspectImport(ReadStatus status, std::vector<Body> bodies, Assembly assembly) {
    if (status == ReadStatus::CANCELLED || WorkScope::Cancelled()) {
        return {};
    }
    if (status != ReadStatus::SUCCESS || !assembly.IsValid(bodies.size())) {
        auto issues                    = std::make_shared<std::vector<ImportIssue>>();
        issues->emplace_back().detail_ = "Incomplete import or invalid assembly";
        return issues;
    }

    /*
     * Workers own distinct slots. Latch a transient observer stop so an unvisited
     * body can never be published as a completed diagnostic.
     */
    std::vector<CheckStatus> checks(bodies.size(), CheckStatus::INVALID_REQUEST);
    std::atomic_bool         stopped{false};
    Detail::ForRows(bodies.size(), 1, [&](std::size_t first, std::size_t last) {
        for (auto i = first; i < last; ++i) {
            if (WorkScope::Cancelled()) {
                stopped.store(true, std::memory_order_relaxed);
                return;
            }
            if (bodies[i]) {
                checks[i] = bodies[i].Check().status_;
            }
        }
    });
    if (stopped.load(std::memory_order_relaxed) || WorkScope::Cancelled()) {
        return {};
    }
    if (std::ranges::all_of(checks, [](auto check) { return check == CheckStatus::SUCCESS; })) {
        return EmptyIssues();
    }

    auto issues = std::make_shared<std::vector<ImportIssue>>();

    /*
     * Only failed checks need occurrence expansion. Retain the first source product
     * and the total number of placements for each shared definition.
     */
    std::vector<const Part*> owners(bodies.size());
    std::vector<std::size_t> counts(bodies.size());
    if (!assembly.parts_.empty()) {
        for (const auto& instance : assembly.Instances(bodies.size())) {
            ++counts[instance.body_];
        }
    }
    for (const auto& part : assembly.parts_) {
        for (const auto i : part.bodies_) {
            if (!owners[i]) {
                owners[i] = &part;
            }
        }
    }
    for (std::size_t i = 0; i < checks.size(); ++i) {
        if (checks[i] == CheckStatus::SUCCESS) {
            continue;
        }
        auto& issue = issues->emplace_back();
        issue.kind_ = ImportIssueKind::NEEDS_REPAIR;
        if (owners[i]) {
            issue.part_  = owners[i]->name_;
            issue.times_ = counts[i];
        }
        issue.detail_ = "Body " + std::to_string(i + 1) + " failed boundary validation";
    }
    return WorkScope::Cancelled() ? nullptr : issues;
}

}

/**
 * @brief Owns the client side of a task independently from its captured input.
 */
struct ImportCheckRun::Handle {
    /**
     * @brief Local signal shared with the queued task.
     */
    CancelToken token_;

    /**
     * @brief All readers receive the same result without copying the vector.
     */
    std::shared_future<Result> result_;

#if !defined(TS_SERIAL)
    /**
     * @brief A worker is present only for automatically scheduled runs.
     */
    std::thread worker_;
#endif

    /**
     * @brief Requests a stop when the final client leaves.
     */
    ~Handle() {
        token_.Cancel();
#if !defined(TS_SERIAL)
        if (worker_.joinable()) {
            /*
             * A callback may release the last client on the worker itself. At that point
             * the task owns its snapshots and token independently of the handle.
             */
            if (worker_.get_id() == std::this_thread::get_id()) {
                worker_.detach();
            } else {
                worker_.join();
            }
        }
#endif
    }
};

/**
 * @brief Captures body snapshots independently of document lifetime.
 * @param geometry Document to inspect.
 * @return Shared result handle and the queue's sole invocation.
 */
std::pair<ImportCheckRun, ImportCheckRun::Task> ImportCheckRun::Prepare(const Geometry& geometry) {
    if (geometry && geometry.bodies_.empty() && geometry.assembly_.parts_.empty()) {
        return {};
    }
    ImportCheckRun run;

    /*
     * Capture the signal separately. Capturing the handle would keep a queued
     * task subscribed even after every caller had abandoned it.
     */
    run.handle_ = std::make_shared<Handle>();
    Task task([status   = geometry.status_,
               bodies   = geometry.bodies_,
               assembly = geometry.assembly_,
               token    = run.handle_->token_,
               parent   = WorkScope::Current()]() mutable {
        const WorkScope inherited(parent);
        const WorkScope local(token);
        return InspectImport(status, std::move(bodies), std::move(assembly));
    });
    run.handle_->result_ = task.get_future().share();
    return {std::move(run), std::move(task)};
}

/**
 * @brief Starts a task with an inline fallback when a thread cannot be created.
 * @param geometry Imported data.
 * @return Handle for polling, cancellation and shared waits.
 */
ImportCheckRun ImportCheckRun::Start(const Geometry& geometry) {
    auto [run, task] = Prepare(geometry);
    if (!task.valid()) {
        return run;
    }
#if defined(TS_SERIAL)
    task();
#else
    auto work = std::make_shared<Task>(std::move(task));
    try {
        run.handle_->worker_ = std::thread([work] { (*work)(); });
    } catch (const std::system_error&) {
        (*work)();
    }
#endif
    return run;
}

/**
 * @brief Polls the result without confusing stopped work with pending work.
 * @return Null for pending work only.
 */
ImportCheckRun::Result ImportCheckRun::Issues() const {
    if (IsRunning()) {
        return {};
    }
    auto result = Wait();
    return result ? result : EmptyIssues();
}

/**
 * @brief Observes the completed result, including an abandoned queue entry.
 * @return Null if the task stopped or did not publish a complete result.
 */
ImportCheckRun::Result ImportCheckRun::Wait() const {
    try {
        return handle_ ? handle_->result_.get() : EmptyIssues();
    } catch (...) {
        return {};
    }
}

/**
 * @brief Examines readiness without consuming the shared result.
 * @return True while the worker is pending.
 */
bool ImportCheckRun::IsRunning() const {
    return handle_ &&
           handle_->result_.wait_for(std::chrono::seconds(0)) != std::future_status::ready;
}

/**
 * @brief Requests cancellation without replacing a committed result.
 */
void ImportCheckRun::Cancel() const noexcept {
    if (handle_) {
        handle_->token_.Cancel();
    }
}

/**
 * @brief Distinguishes aborted checks from successful empty results.
 * @return True on stopped work.
 */
bool ImportCheckRun::Stopped() const {
    return !IsRunning() && !Wait();
}

}
