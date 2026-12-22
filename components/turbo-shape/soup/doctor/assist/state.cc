/**
 * @file state.cc
 * @brief Implements stale edit detection and revision-safe history navigation.
 */

#include "state.h"

#include <cstring>

namespace XOS::TS::SoupDoctor {

/**
 * @brief Captures the full input, including UV seams, normals and loose data.
 * @param target Non-owning destination for accepted edits.
 */
Session::State::State(Soup& target) : target_(target) {
    history_.emplace_back(std::make_shared<const Soup>(target), Detail::Constraints{});
}

/**
 * @brief Returns the current source snapshot.
 * @return Borrowed immutable revision.
 */
const Soup& Session::State::Source() const noexcept {
    return *history_[cursor_].first;
}

/**
 * @brief Returns the current revision's selection storage.
 * @return Borrowed mutable constraints.
 */
Detail::Constraints& Session::State::Edits() noexcept {
    return history_[cursor_].second;
}

/**
 * @brief Compares exact packed data, including padding slots and independent charts.
 * @return True only when replacing the target cannot overwrite an external edit.
 */
bool Session::State::Current() const noexcept {
    const auto& source = Source();
    const auto  same   = [](const auto& a, const auto& b) {
        return a.BytesCount() == b.BytesCount() &&
               (!a.BytesCount() || !std::memcmp(a.Data(), b.Data(), a.BytesCount()));
    };
    return same(source.Vertices(), target_.Vertices()) &&
           same(source.VerticesNormal(), target_.VerticesNormal()) &&
           same(source.VerticesColor(), target_.VerticesColor()) &&
           same(source.VerticesUv(), target_.VerticesUv()) &&
           same(source.FacesNormal(), target_.FacesNormal()) &&
           same(source.FacesIndices(), target_.FacesIndices()) &&
           same(source.FacesVerticesCount(), target_.FacesVerticesCount()) &&
           same(source.FacesVerticesStart(), target_.FacesVerticesStart()) &&
           same(source.FacesVerticesUv(), target_.FacesVerticesUv()) &&
           same(source.LooseEdgesIndices(), target_.LooseEdgesIndices());
}

/**
 * @brief Restores the complete requested revision without editing stored snapshots.
 * @param index Destination history slot.
 * @return False for an unavailable slot or externally modified target.
 */
bool Session::State::Restore(size_t index) {
    if (index >= history_.size() || !Current()) {
        return false;
    }
    Soup copy = *history_[index].first;
    target_   = std::move(copy);
    cursor_   = index;
    analysis_.reset();
    Select(true);
    return true;
}

/**
 * @brief Revokes every outstanding proposal after a change of intent.
 * @param valid Whether the last command succeeded.
 * @return The same command status.
 */
bool Session::State::Select(bool valid) noexcept {
    token_.reset();
    latest_            = {};
    invalid_selection_ = !valid;
    return valid;
}

}
