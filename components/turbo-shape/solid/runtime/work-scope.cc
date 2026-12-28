/**
 * @file work-scope.cc
 * @brief Restores enclosing work controls across early returns and exceptions.
 * @details C++20 adaptation of SolidCraft watch, stop and ops cancel. See solid/NOTICE.
 */

#include "work-scope.h"

#include <algorithm>

namespace XOS::TS::Solid {
namespace {
/**
 * @brief Borrowed from the innermost scope, with no allocation for unobserved calls.
 */
thread_local const WorkContext* active = nullptr;
}

/**
 * @brief Puts the inner operation first in the ordered chain before publishing it.
 * @param token Signal to join with the current operation's signals.
 */
WorkScope::WorkScope(const CancelToken& token) : context_(Current()), previous_(active) {
    context_.token_ = context_.token_ ? token.Either(*context_.token_) : token;
    active          = &context_;
}

/**
 * @brief Combines distinct job handles without forwarding child stops to their parents.
 * @param stop Entering job.
 */
WorkScope::WorkScope(const Stop& stop) : context_(Current()), previous_(active) {
    context_.stop_ = context_.stop_ ? context_.stop_->Join(stop) : stop;
    active         = &context_;
}

/**
 * @brief Installs a progress observer for this block.
 * @param watch Shared observer or null.
 */
WorkScope::WorkScope(std::shared_ptr<Watch> watch) noexcept
    : context_(Current()), previous_(active) {
    context_.watch_ = std::move(watch);
    active          = &context_;
}

/**
 * @brief Replaces every hook for an explicitly scoped worker.
 * @param context Owned snapshot to share.
 */
WorkScope::WorkScope(const WorkContext& context) noexcept : context_(context), previous_(active) {
    active = &context_;
}

/**
 * @brief Restores the active controls before destroying this scope.
 */
WorkScope::~WorkScope() {
    active = previous_;
}

/**
 * @brief Captures the top of the stack without spending any polls.
 * @return Snapshot or an empty context.
 */
WorkContext WorkScope::Current() noexcept {
    return active ? *active : WorkContext{};
}

/**
 * @brief Shares the enclosing job's stop signal.
 * @return Signal if a job is installed.
 */
std::optional<CancelToken> WorkScope::StopToken() noexcept {
    if (active && active->stop_) {
        return active->stop_->Token();
    }
    return {};
}

/**
 * @brief Evaluates the operation budget exactly once at a work boundary.
 * @return True if a token or the observer requested cancellation.
 */
bool WorkScope::Cancelled() noexcept {
    return active && ((active->token_ && active->token_->IsCancelled()) ||
                      (active->stop_ && active->stop_->IsStopped()) ||
                      (active->watch_ && active->watch_->Cancelled()));
}

/**
 * @brief Notifies the current observer only while work is still live.
 * @param stage Static operation stage.
 * @param done Completed units.
 * @param total Number of units in this stage.
 * @return False if cancellation was already observed.
 */
bool WorkScope::Report(std::string_view stage, std::size_t done, std::size_t total) noexcept {
    if (Cancelled()) {
        return false;
    }
    if (active && active->watch_) {
        active->watch_->Progress(stage, std::min(done, total), total);
    }
    return true;
}

}
