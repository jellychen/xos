/**
 * @file comparison.cc
 * @brief Collect complete version differences without touching the live file tree.
 */

#include "comparison.h"

namespace XOS::PocketFolder {

namespace {

/**
 * @brief Resolve the file type at the endpoint where the path still exists.
 * @param space Pinned reader.
 * @param from Baseline snapshot.
 * @param to Target snapshot.
 * @param owner Weak lifetime token for cancellation between file lookups.
 * @param result Sorted paths and corresponding change kinds.
 * @return SUCCESS only for a complete comparison.
 */
Status ReadChanges(
    Workspace&                 space,
    std::int64_t               from,
    std::int64_t               to,
    const std::weak_ptr<void>& owner,
    Comparison&                result) {
    if (owner.expired()) {
        return Status::CANCELLED;
    }
    const auto status = space.DiffVersions(from, to, result.paths_);
    if (status != Status::SUCCESS) {
        return status;
    }
    result.types_.reserve(result.paths_.size());
    for (const auto& path : result.paths_) {
        if (owner.expired()) {
            return Status::CANCELLED;
        }
        Strata::Version before;
        Strata::Version after;
        const auto      left  = space.At(from).Stat(path, before);
        const auto      right = space.At(to).Stat(path, after);
        if (left != Status::SUCCESS && left != Status::NOT_FOUND) {
            return left;
        }
        if (right != Status::SUCCESS && right != Status::NOT_FOUND) {
            return right;
        }
        if (left == Status::NOT_FOUND && right == Status::NOT_FOUND) {
            return Status::NOT_FOUND;
        }
        const auto  kind  = left == Status::NOT_FOUND    ? ChangeKind::ADDED
                            : right == Status::NOT_FOUND ? ChangeKind::DELETED
                                                         : ChangeKind::MODIFIED;
        const auto& entry = right == Status::NOT_FOUND ? before : after;
        ++result.counts_[static_cast<std::size_t>(kind)];
        result.types_.push_back({kind, (entry.mode_ & 0170000) == 0040000});
    }
    return Status::SUCCESS;
}

}  // namespace

/**
 * @brief Admit a single immutable comparison and reserve its workspace.
 * @param volume Open parent catalog.
 * @param mounted Existing service, if any.
 * @param name Workspace name.
 * @param from Baseline snapshot.
 * @param to Target snapshot.
 * @param owner Lifetime token.
 * @param done Result receiver on the UI thread.
 * @return Admission status.
 */
Status ComparisonTask::Start(
    Volume&             volume,
    Mount*              mounted,
    const std::string&  name,
    std::int64_t        from,
    std::int64_t        to,
    std::weak_ptr<void> owner,
    Completion          done) {
    if (Active()) {
        return Status::BUSY;
    }
    if (name.empty() || from <= 0 || to <= 0 || !done || owner.expired()) {
        return Status::INVALID_ARGUMENT;
    }
    const bool shared = mounted != nullptr;
    try {
        auto       session = std::make_unique<Workspace>();
        const auto opened  = OpenSession(volume, name, *session, shared);
        if (opened != Status::SUCCESS) {
            return opened;
        }
        work_ = std::async(std::launch::async, [own = std::move(session), shared, owner, from, to] {
            Comparison result;
            auto       status = ReadChanges(*own, from, to, owner, result);
            const auto closed = CloseSession(*own, shared);
            if (status == Status::SUCCESS) {
                status = closed;
            }
            return std::pair{status, std::move(result)};
        });
    } catch (const std::bad_alloc&) {
        return Status::NO_MEMORY;
    } catch (const std::system_error&) {
        return Status::IO_ERROR;
    }
    owner_ = std::move(owner);
    done_  = std::move(done);
    return Status::SUCCESS;
}

/**
 * @brief Deliver only complete results. Never update a replacement modal.
 */
void ComparisonTask::Poll() {
    if (!Active() || work_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        return;
    }
    auto                          done  = std::move(done_);
    auto                          owner = owner_.lock();
    std::pair<Status, Comparison> outcome;
    try {
        outcome = work_.get();
    } catch (const std::bad_alloc&) {
        outcome.first = Status::NO_MEMORY;
    } catch (const std::exception&) {
        outcome.first = Status::IO_ERROR;
    }
    if (owner) {
        done(
            outcome.first,
            outcome.first == Status::SUCCESS ? std::move(outcome.second) : Comparison{});
    }
}

/**
 * @brief Release the workspace lease before destroying a mount or the parent volume.
 */
void ComparisonTask::Drain() {
    owner_.reset();
    if (Active()) {
        work_.wait();
        Poll();
    }
}

}  // namespace XOS::PocketFolder
