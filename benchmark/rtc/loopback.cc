/**
 * @file loopback.cc
 * @brief Verifies data, voice and video over two native WebRTC connections.
 */

#include "components/rtc/session.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <future>
#include <iostream>
#include <thread>

namespace {

using namespace XOS::Rtc;
using namespace std::chrono_literals;

/**
 * @brief Check the operation before releasing its payload.
 * @tparam T Value carried by the result, or void.
 * @param result Result of the operation.
 * @return Owned success value, if any.
 */
template <class T>
T Require(Result<T>&& result) {
    if (!result) {
        std::cerr << result.GetError().message_ << '\n';
        // A peer may still be waiting in std::async. CRT shutdown can wait for it forever.
        std::_Exit(EXIT_FAILURE);
    }
    if constexpr (!std::is_void_v<T>) {
        return std::move(result).GetValue();
    }
}

/**
 * @brief Fail when an expected rejection has the wrong category.
 * @tparam T Payload type of the operation.
 * @param result Result to check.
 * @param expected Required error category.
 */
template <class T>
void RequireError(const Result<T>& result, ErrorCode expected) {
    if (result || result.GetError().code_ != expected) {
        std::cerr << "Unexpected result or error category\n";
        std::_Exit(EXIT_FAILURE);
    }
}

/**
 * @brief Negotiate, transport synthetic media and tear down both peers.
 * @param mode Selected data, voice, video or combined call.
 * @return Zero when all enabled transports deliver their payloads.
 */
int ExerciseCall(std::string_view mode) {
    /*
     * These payloads are distinct from transport keepalives, silent audio and black frames.
     */
    constexpr std::array<std::uint8_t, 4> kMessage{0, 1, 0xFE, 0xFF};
    constexpr int                         kWidth      = 64;
    constexpr int                         kHeight     = 48;
    constexpr std::size_t                 kFrameBytes = kWidth * kHeight * 4;
    std::array<std::uint8_t, kFrameBytes> camera{};
    for (std::size_t offset = 0; offset < camera.size(); offset += 4) {
        camera[offset + 2] = 255;
        camera[offset + 3] = 255;
    }

    /*
     * Callbacks publish success atomically from the native threads.
     */
    std::array<std::atomic_bool, 2> gotData{};
    std::array<std::atomic_bool, 2> gotVideo{};
    std::array<std::atomic_bool, 2> connected{};
    Options                         options;
    if (mode == "data") {
        options = Options::DataOnly();
    } else if (mode == "voice") {
        options = Options::VoiceCall();
    } else if (mode == "video") {
        options = Options::VideoCall();
    } else if (mode != "all") {
        return EXIT_FAILURE;
    }
    options.include_loopback_ = true;
    /*
     * Register a separate receipt for each endpoint so success in one direction cannot
     * hide a missing receiver, failed return path or lost state change on the other.
     */
    std::array<Options, 2> endpoints{options, options};
    for (std::size_t index = 0; index < endpoints.size(); ++index) {
        endpoints[index].on_state_ = [&, index](State state) {
            if (state == State::CONNECTED) {
                connected[index] = true;
            }
        };
        endpoints[index].on_data_ = [&, index](std::span<const std::uint8_t> bytes) {
            if (std::equal(bytes.begin(), bytes.end(), kMessage.begin(), kMessage.end())) {
                gotData[index] = true;
            }
        };
        endpoints[index].on_video_ =
            [&, index](std::span<const std::uint8_t> bgra, int width, int height) {
                if (width == kWidth && height == kHeight && bgra.size() == kFrameBytes &&
                    bgra[2] > 200) {
                    gotVideo[index] = true;
                }
            };
    }

    Options invalid;
    invalid.timeout_ = 0ms;
    RequireError(Session::Open(invalid), ErrorCode::INVALID_ARGUMENT);
    RequireError(Session::Connect({}), ErrorCode::INVALID_ARGUMENT);
    RequireError(Session::AcceptCall("", {}), ErrorCode::INVALID_ARGUMENT);
    auto disabled  = Options::DataOnly();
    disabled.data_ = false;
    RequireError(Session::Open(disabled), ErrorCode::INVALID_ARGUMENT);
    auto fresh = Require(Session::Open());
    RequireError(fresh->Accept(""), ErrorCode::INVALID_STATE);
    RequireError(fresh->Answer("invalid SDP"), ErrorCode::INVALID_ARGUMENT);
    RequireError(fresh->WaitUntilConnected(), ErrorCode::INVALID_STATE);
    RequireError(fresh->SendData({}), ErrorCode::INVALID_ARGUMENT);
    RequireError(fresh->SendData(kMessage), ErrorCode::NOT_READY);
    RequireError(fresh->SendAudio({}), ErrorCode::INVALID_ARGUMENT);
    RequireError(fresh->ReadAudio({}), ErrorCode::INVALID_ARGUMENT);
    RequireError(fresh->SendVideo(camera, kWidth - 1, kHeight), ErrorCode::INVALID_ARGUMENT);
    fresh.reset();

    /*
     * A signaling service can attach its own diagnostic for the caller.
     */
    if (mode == "data") {
        auto rejected = Session::Connect(
            [](std::string_view) {
                return Result<std::string>::Failure({ErrorCode::SIGNALING, "Peer declined"});
            },
            options);
        RequireError(rejected, ErrorCode::SIGNALING);
        if (rejected.GetError().message_ != "Peer declined") {
            return EXIT_FAILURE;
        }
    }

    /*
     * The test signaling service exchanges the two SDP messages across application workers.
     */
    std::promise<std::string> offer;
    std::promise<std::string> answer;
    auto                      incomingOffer  = offer.get_future();
    auto                      incomingAnswer = answer.get_future();
    std::promise<Session*>    accepted;
    std::promise<void>        finishCall;
    auto                      incoming = std::async(std::launch::async, [&] {
        auto session = Require(Session::AcceptCall(
            incomingOffer.get(),
            [&](std::string_view sdp) {
                answer.set_value(std::string(sdp));
                return Result<void>::Success();
            },
            endpoints[1]));
        accepted.set_value(session.get());
        finishCall.get_future().wait();
    });

    auto  caller = Require(Session::Connect(
        [&](std::string_view sdp) {
            offer.set_value(std::string(sdp));
            if (incomingAnswer.wait_for(10s) != std::future_status::ready) {
                return Result<std::string>::Failure(
                    {ErrorCode::SIGNALING, "Test answer timed out"});
            }
            return Result<std::string>::Success(incomingAnswer.get());
        },
        endpoints[0]));
    auto* callee = accepted.get_future().get();

    if (options.data_) {
        Require(caller->SendData(kMessage));
        Require(callee->SendData(kMessage));
    } else {
        RequireError(caller->SendData(kMessage), ErrorCode::INVALID_STATE);
    }
    if (!options.video_) {
        RequireError(caller->SendVideo(camera, kWidth, kHeight), ErrorCode::INVALID_STATE);
    }

    /*
     * Simulate the audio device clocks at 10 ms and publish video every 30 ms.
     */
    AudioBlock microphone{};
    AudioBlock speaker{};
    for (std::size_t index = 0; index < microphone.size(); ++index) {
        microphone[index] = static_cast<std::int16_t>(9000 * std::sin(index * 0.1047197551));
    }
    std::array<Session*, 2> peers{caller.get(), callee};
    std::array<bool, 2>     gotAudio{};
    const auto              firstTick = std::chrono::steady_clock::now();
    for (int tick = 0; tick < 350; ++tick) {
        bool complete = true;
        for (std::size_t index = 0; index < peers.size(); ++index) {
            auto& peer = *peers[index];
            if (options.audio_) {
                Require(peer.SendAudio(microphone));
                Require(peer.ReadAudio(speaker));
                gotAudio[index] |=
                    std::any_of(speaker.begin(), speaker.end(), [](std::int16_t sample) {
                        return std::abs(static_cast<int>(sample)) > 500;
                    });
            } else if (tick == 0) {
                RequireError(peer.SendAudio(microphone), ErrorCode::INVALID_STATE);
                RequireError(peer.ReadAudio(speaker), ErrorCode::INVALID_STATE);
            }
            if (options.video_ && tick % 3 == 0) {
                Require(peer.SendVideo(camera, kWidth, kHeight));
            }
            complete &= connected[index] && (!options.data_ || gotData[index]) &&
                        (!options.video_ || gotVideo[index]) &&
                        (!options.audio_ || gotAudio[index]);
        }
        if (complete) {
            std::cout << mode << " call delivered all enabled payloads\n";
            finishCall.set_value();
            incoming.get();
            return EXIT_SUCCESS;
        }
        std::this_thread::sleep_until(firstTick + kAudioBlockDuration * (tick + 1));
    }

    finishCall.set_value();
    incoming.get();
    for (std::size_t index = 0; index < peers.size(); ++index) {
        std::cerr << "Peer " << index << " connected=" << connected[index]
                  << ", data=" << gotData[index] << ", voice=" << gotAudio[index]
                  << ", video=" << gotVideo[index] << '\n';
    }
    return EXIT_FAILURE;
}

}

/**
 * @brief Place two successive calls on a single application thread.
 * @param argc Argument count including the executable name.
 * @param argv Optional media preset.
 * @return Zero when each call connects and delivers the enabled payloads.
 */
int main(int argc, char** argv) {
    if (IsCurrentSystemSupported() != XOS::SystemSupport::SUPPORTED) {
        return EXIT_FAILURE;
    }
    const std::string_view mode = argc > 1 ? argv[1] : "all";
    return ExerciseCall(mode) == EXIT_SUCCESS ? ExerciseCall(mode) : EXIT_FAILURE;
}
