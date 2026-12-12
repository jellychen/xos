/**
 * @file negotiation.cc
 * @brief Exchanges complete ICE-gathered session descriptions.
 */

#include "peer.h"

#include "description-observer.h"

#include <api/make_ref_counted.h>

namespace XOS::Rtc::Detail {

/**
 * @brief Complete the candidate gathering latch.
 * @param state Current ICE gathering state.
 */
void Peer::OnIceGatheringChange(webrtc::PeerConnectionInterface::IceGatheringState state) {
    if (state == webrtc::PeerConnectionInterface::kIceGatheringComplete) {
        std::lock_guard lock(mutex_);
        complete_ = true;
        gathered_.notify_one();
    }
}

/**
 * @brief Set the automatically selected local description and serialize its final candidates.
 * @param deadline End of the caller's wait budget.
 * @return Complete local SDP or a diagnostic.
 */
Result<std::string> Peer::Local(std::chrono::steady_clock::time_point deadline) {
    auto observer = NativeRtc::make_ref_counted<DescriptionObserver>();
    peer_->SetLocalDescription(observer.get());
    auto status = observer->WaitUntil(deadline);
    if (!status) {
        return Result<std::string>::Failure(status.GetError());
    }
    {
        std::unique_lock lock(mutex_);
        if (!gathered_.wait_until(lock, deadline, [this] { return complete_; })) {
            return Result<std::string>::Failure(
                {ErrorCode::TIMEOUT,
                 "ICE gathering timed out. Check ICE servers and open a new session"});
        }
    }
    std::string sdp;
    const bool  serialized = signaling_->BlockingCall([&] {
        const auto* local = peer_->local_description();
        return local && local->ToString(&sdp);
    });
    if (!serialized) {
        return Result<std::string>::Failure({ErrorCode::BACKEND, "Serializing local SDP failed"});
    }
    return Result<std::string>::Success(std::move(sdp));
}

/**
 * @brief Apply the supplied remote description.
 * @param type Description role.
 * @param sdp Serialized description.
 * @param deadline End of the wait budget.
 * @return Rejection, timeout or success.
 */
Result<void> Peer::Remote(
    webrtc::SdpType                       type,
    std::string_view                      sdp,
    std::chrono::steady_clock::time_point deadline) {
    if (sdp.empty() || sdp.size() > 1024 * 1024) {
        return Result<void>::Failure(
            {ErrorCode::INVALID_ARGUMENT, "SDP must contain 1 to 1048576 bytes"});
    }
    webrtc::SdpParseError error;
    auto description = webrtc::CreateSessionDescription(type, std::string(sdp), &error);
    if (!description) {
        return Result<void>::Failure(
            {ErrorCode::INVALID_ARGUMENT, "Invalid SDP: " + error.description});
    }
    auto observer = NativeRtc::make_ref_counted<DescriptionObserver>();
    peer_->SetRemoteDescription(observer.get(), description.release());
    return observer->WaitUntil(deadline);
}

/**
 * @brief Start the initiator's single offer exchange.
 * @return Local offer with candidates or failure.
 */
Result<std::string> Peer::Offer() {
    if (started_) {
        return Result<std::string>::Failure(
            {ErrorCode::INVALID_STATE, "Offer requires a fresh session"});
    }
    started_         = true;
    auto offer       = Local(std::chrono::steady_clock::now() + options_.timeout_);
    awaiting_answer_ = static_cast<bool>(offer);
    return offer;
}

/**
 * @brief Apply the remote offer before creating the local answer.
 * @param offer Complete remote offer.
 * @return Complete local answer or failure.
 */
Result<std::string> Peer::Answer(std::string_view offer) {
    if (started_) {
        return Result<std::string>::Failure(
            {ErrorCode::INVALID_STATE, "Answer requires a fresh session"});
    }
    const auto deadline = std::chrono::steady_clock::now() + options_.timeout_;
    auto       applied  = Remote(webrtc::SdpType::kOffer, offer, deadline);
    started_            = applied || applied.GetError().code_ != ErrorCode::INVALID_ARGUMENT;
    if (!applied) {
        return Result<std::string>::Failure(applied.GetError());
    }
    auto answer = Local(deadline);
    negotiated_ = static_cast<bool>(answer);
    return answer;
}

/**
 * @brief Complete an outstanding offer.
 * @param answer Complete remote answer.
 * @return Description application status.
 */
Result<void> Peer::Accept(std::string_view answer) {
    if (!awaiting_answer_) {
        return Result<void>::Failure(
            {ErrorCode::INVALID_STATE, "Accept requires an outstanding offer"});
    }
    auto applied = Remote(
        webrtc::SdpType::kAnswer, answer, std::chrono::steady_clock::now() + options_.timeout_);
    awaiting_answer_ = !applied && applied.GetError().code_ == ErrorCode::INVALID_ARGUMENT;
    negotiated_      = static_cast<bool>(applied);
    return applied;
}

/**
 * @brief Wait until both the peer and its optional data channel can carry traffic.
 * @return Successful connection, premature use, transport failure or timeout.
 */
Result<void> Peer::WaitUntilConnected() {
    if (!negotiated_) {
        return Result<void>::Failure(
            {ErrorCode::INVALID_STATE, "WaitUntilConnected requires a completed SDP exchange"});
    }

    const auto       deadline = std::chrono::steady_clock::now() + options_.timeout_;
    std::unique_lock lock(mutex_);
    for (;;) {
        /*
         * A channel proxy may call the signaling thread synchronously. Release the lock before
         * querying it so a concurrent observer can publish the transition and return.
         */
        const auto revision = transport_revision_;
        lock.unlock();
        const auto state   = GetState();
        const auto channel = channel_ ? channel_->state() : webrtc::DataChannelInterface::kOpen;
        if (state == State::FAILED || state == State::CLOSED ||
            channel == webrtc::DataChannelInterface::kClosed ||
            channel == webrtc::DataChannelInterface::kClosing) {
            return Result<void>::Failure(
                {ErrorCode::CONNECTION_FAILED, "RTC transport closed or failed during connection"});
        }
        if (state == State::CONNECTED && channel == webrtc::DataChannelInterface::kOpen &&
            (!options_.audio_ || audio_->IsReady())) {
            return Result<void>::Success();
        }
        lock.lock();
        if (std::chrono::steady_clock::now() >= deadline ||
            !transport_changed_.wait_until(
                lock, deadline, [&] { return revision != transport_revision_; })) {
            break;
        }
    }
    return Result<void>::Failure(
        {ErrorCode::TIMEOUT, "Connecting timed out. Check reachability and TURN configuration"});
}

}
