/**
 * @file sample.cc
 * @brief Manage the lifetime of one mapped sample.
 */

#include "sample.h"

#include "session.h"

#include <utility>

namespace XOS::Sme {

/**
 * @brief Transfer the lease without moving the payload.
 * @param other Source left empty.
 */
Sample::Sample(Sample&& other) noexcept
    : session_(std::move(other.session_)), slot_(other.slot_), info_(other.info_) {
}

/**
 * @brief Release any current lease and transfer another.
 * @param other Lease to consume.
 * @return This object.
 */
Sample& Sample::operator=(Sample&& other) noexcept {
    if (this != &other) {
        Release();
        session_ = std::move(other.session_);
        slot_    = other.slot_;
        info_    = other.info_;
    }
    return *this;
}

/**
 * @brief Return this lease even after the owning port has been destroyed.
 */
Sample::~Sample() {
    Release();
}

/**
 * @brief Borrow the immutable payload without copying.
 * @return Read view valid until this lease ends.
 */
std::span<const std::byte> Sample::Bytes() const noexcept {
    if (!session_) {
        return {};
    }
    return session_->View(slot_, static_cast<std::size_t>(info_.size_));
}

/**
 * @brief Adopt a slot already reserved under the service guard.
 * @param session Session keeping the port and mapping alive.
 * @param slot Valid pool index.
 * @param info Local message header.
 */
Sample::Sample(
    const std::shared_ptr<Detail::Session>& session,
    std::uint32_t                           slot,
    const Message&                          info) noexcept
    : session_(session), slot_(slot), info_(info) {
}

/**
 * @brief Drop this reference exactly once.
 */
void Sample::Release() noexcept {
    if (session_) {
        session_->Release(slot_, false);
        session_.reset();
    }
}

/**
 * @brief View the payload as length-delimited text without allocation or decoding.
 * @return Borrowed text valid until this sample is released.
 */
std::string_view Sample::Text() const noexcept {
    const auto bytes = Bytes();
    if (bytes.empty()) {
        return {};
    }
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

/**
 * @brief Inspect the header captured at receive time.
 * @return Header borrowed from this sample.
 */
const Message& Sample::Info() const noexcept {
    return info_;
}

}  // namespace XOS::Sme
