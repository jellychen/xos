/**
 * @file session.cc
 * @brief Validates caller configuration before native initialization.
 */

#include "session.h"

#include "peer.h"

namespace XOS::Rtc {

/**
 * @brief Report the native backend without starting the session workers.
 * @return SUPPORTED when WebRTC is linked into this build.
 */
XOS::SystemSupport IsCurrentSystemSupported() noexcept {
    return XOS::SystemSupport::SUPPORTED;
}

/**
 * @brief Open one endpoint on the application worker.
 * @param options Media and connection configuration.
 * @return An exclusive session or the first startup error.
 */
Result<std::unique_ptr<Session>> Session::Open(const Options& options) {
    if (!options.audio_ && !options.video_ && !options.data_) {
        return Result<std::unique_ptr<Session>>::Failure(
            {ErrorCode::INVALID_ARGUMENT,
             "Enable data, audio or video before opening the session"});
    }
    if (options.timeout_.count() <= 0 || options.timeout_ > std::chrono::minutes(10)) {
        return Result<std::unique_ptr<Session>>::Failure(
            {ErrorCode::INVALID_ARGUMENT, "Set a negotiation timeout between 1 ms and 10 minutes"});
    }
    auto peer   = std::make_unique<Detail::Peer>(options);
    auto status = peer->Start();
    if (!status) {
        return Result<std::unique_ptr<Session>>::Failure(status.GetError());
    }
    return Result<std::unique_ptr<Session>>::Success(std::move(peer));
}

/**
 * @brief Run the outgoing call workflow on one application worker.
 * @param exchange Application service that returns the reply SDP.
 * @param options Media selection, ICE servers and callbacks.
 * @return Connected session, or the first setup, signaling or transport failure.
 */
Result<std::unique_ptr<Session>> Session::Connect(
    const std::function<Result<std::string>(std::string_view)>& exchange,
    const Options&                                              options) {
    if (!exchange) {
        return Result<std::unique_ptr<Session>>::Failure(
            {ErrorCode::INVALID_ARGUMENT, "Connect requires a signaling exchange"});
    }

    auto opened = Open(options);
    if (!opened) {
        return opened;
    }
    auto& session = *opened.GetValue();
    auto  offer   = session.Offer();
    if (!offer) {
        return Result<std::unique_ptr<Session>>::Failure(offer.GetError());
    }
    auto answer = exchange(offer.GetValue());
    if (!answer) {
        return Result<std::unique_ptr<Session>>::Failure(answer.GetError());
    }
    auto accepted = session.Accept(answer.GetValue());
    if (!accepted) {
        return Result<std::unique_ptr<Session>>::Failure(accepted.GetError());
    }
    auto connected = session.WaitUntilConnected();
    if (!connected) {
        return Result<std::unique_ptr<Session>>::Failure(connected.GetError());
    }
    return opened;
}

/**
 * @brief Run the incoming call workflow on one application worker.
 * @param offer Complete initiator SDP.
 * @param sendAnswer Application callback that sends the complete answer back.
 * @param options Media selection, ICE servers and callbacks.
 * @return Connected session, or the first setup, signaling or transport failure.
 */
Result<std::unique_ptr<Session>> Session::AcceptCall(
    std::string_view                                     offer,
    const std::function<Result<void>(std::string_view)>& sendAnswer,
    const Options&                                       options) {
    if (!sendAnswer) {
        return Result<std::unique_ptr<Session>>::Failure(
            {ErrorCode::INVALID_ARGUMENT, "AcceptCall requires an answer sender"});
    }

    auto opened = Open(options);
    if (!opened) {
        return opened;
    }
    auto& session = *opened.GetValue();
    auto  answer  = session.Answer(offer);
    if (!answer) {
        return Result<std::unique_ptr<Session>>::Failure(answer.GetError());
    }
    auto sent = sendAnswer(answer.GetValue());
    if (!sent) {
        return Result<std::unique_ptr<Session>>::Failure(sent.GetError());
    }
    auto connected = session.WaitUntilConnected();
    if (!connected) {
        return Result<std::unique_ptr<Session>>::Failure(connected.GetError());
    }
    return opened;
}

}
