/**
 * @file peer.cc
 * @brief Creates and tears down the native peer in dependency order.
 */

#include "peer.h"

#include "native-error.h"

#include <api/audio_codecs/builtin_audio_decoder_factory.h>
#include <api/audio_codecs/builtin_audio_encoder_factory.h>
#include <api/create_peerconnection_factory.h>
#include <api/make_ref_counted.h>
#if defined(XOS_RTC_WEBRTC_M120)
#include <api/video_codecs/video_decoder_factory_template.h>
#include <api/video_codecs/video_decoder_factory_template_libvpx_vp8_adapter.h>
#include <api/video_codecs/video_encoder_factory_template.h>
#include <api/video_codecs/video_encoder_factory_template_libvpx_vp8_adapter.h>
#else
#include <api/video_codecs/builtin_video_decoder_factory.h>
#include <api/video_codecs/builtin_video_encoder_factory.h>
#endif
#include <rtc_base/ssl_adapter.h>

namespace XOS::Rtc::Detail {

/**
 * @brief Create native workers, transports and enabled tracks.
 * @return Success or a diagnostic from the failing initialization stage.
 */
Result<void> Peer::Start() {
#if defined(WEBRTC_WIN)
    if (const int error = winsock_.error()) {
        return Result<void>::Failure(
            {ErrorCode::BACKEND, "Starting Winsock failed with error " + std::to_string(error)});
    }
#endif
    /*
     * Keep process-wide TLS initialized while independent sessions can still create transports.
     */
    static const bool kSslReady = NativeRtc::InitializeSSL();
    network_                    = NativeRtc::Thread::CreateWithSocketServer();
    worker_                     = NativeRtc::Thread::Create();
    signaling_                  = NativeRtc::Thread::Create();
    if (!kSslReady || !network_ || !worker_ || !signaling_ || !network_->Start() ||
        !worker_->Start() || !signaling_->Start()) {
        return Result<void>::Failure({ErrorCode::BACKEND, "Starting WebRTC workers or TLS failed"});
    }
    /*
     * Install the PCM bridge before constructing media so WebRTC will use the app's device clocks.
     */
    audio_ = NativeRtc::make_ref_counted<AudioDevice>([this] { NotifyTransportChange(); });
    std::unique_ptr<webrtc::VideoEncoderFactory> encoder;
    std::unique_ptr<webrtc::VideoDecoderFactory> decoder;
    if (options_.video_) {
#if defined(XOS_RTC_WEBRTC_M120)
        /*
         * The OHOS archive exports the VP8 codec implementations directly.
         */
        encoder = std::make_unique<
            webrtc::VideoEncoderFactoryTemplate<webrtc::LibvpxVp8EncoderTemplateAdapter>>();
        decoder = std::make_unique<
            webrtc::VideoDecoderFactoryTemplate<webrtc::LibvpxVp8DecoderTemplateAdapter>>();
#else
        encoder = webrtc::CreateBuiltinVideoEncoderFactory();
        decoder = webrtc::CreateBuiltinVideoDecoderFactory();
#endif
    }
    factory_ = webrtc::CreatePeerConnectionFactory(
        network_.get(),
        worker_.get(),
        signaling_.get(),
        audio_,
        webrtc::CreateBuiltinAudioEncoderFactory(),
        webrtc::CreateBuiltinAudioDecoderFactory(),
        std::move(encoder),
        std::move(decoder),
        nullptr,
        nullptr);
    if (!factory_) {
        return Result<void>::Failure({ErrorCode::BACKEND, "Creating WebRTC factory failed"});
    }
    if (options_.include_loopback_) {
        webrtc::PeerConnectionFactoryInterface::Options factoryOptions;
        factoryOptions.network_ignore_mask = 0;
        factory_->SetOptions(factoryOptions);
    }
    /*
     * Unified Plan gives each kind of input its own transceiver on one peer connection.
     */
    webrtc::PeerConnectionInterface::RTCConfiguration config;
    config.sdp_semantics = webrtc::SdpSemantics::kUnifiedPlan;
    for (const auto& server : options_.servers_) {
        webrtc::PeerConnectionInterface::IceServer ice;
        ice.urls     = {server.url_};
        ice.username = server.username_;
        ice.password = server.password_;
        config.servers.push_back(std::move(ice));
    }
    auto connection =
        factory_->CreatePeerConnectionOrError(config, webrtc::PeerConnectionDependencies(this));
    if (!connection.ok()) {
        return Result<void>::Failure(FromNative("Creating peer", connection.error()));
    }
    peer_ = connection.MoveValue();
    if (options_.audio_) {
        auto track  = factory_->CreateAudioTrack("voice", nullptr);
        auto sender = peer_->AddTrack(track, {"call"});
        if (!sender.ok()) {
            return Result<void>::Failure(FromNative("Adding track", sender.error()));
        }
    }
    if (options_.video_) {
        video_ =
            signaling_->BlockingCall([] { return NativeRtc::make_ref_counted<VideoSource>(); });
        auto track  = factory_->CreateVideoTrack(video_, "camera");
        auto sender = peer_->AddTrack(track, {"call"});
        if (!sender.ok()) {
            return Result<void>::Failure(FromNative("Adding track", sender.error()));
        }
    }
    /*
     * Both peers reserve the same SCTP stream at startup. This keeps the application channel
     * stable regardless of which endpoint initiated the call.
     */
    if (options_.data_) {
        webrtc::DataChannelInit config;
        config.negotiated = true;
        config.id         = 0;
        auto channel      = peer_->CreateDataChannelOrError("data", &config);
        if (!channel.ok()) {
            return Result<void>::Failure(FromNative("Creating data channel", channel.error()));
        }
        channel_ = channel.MoveValue();
        channel_->RegisterObserver(this);
    }
    return Result<void>::Success();
}

/**
 * @brief Stop native producers while callbacks and their targets are still alive.
 */
Peer::~Peer() {
    /*
     * WebRTC may destroy its voice engine later on the worker and call StopPlayout()
     * even after releasing the factory. Drain the observer while this peer is alive.
     */
    if (audio_) {
        audio_->DetachObserver();
    }
    if (peer_) {
        /*
         * Detach native sinks before freeing their target and keep workers available until
         * releasing the connection and factory has completed.
         */
        signaling_->BlockingCall([this] {
            if (channel_) {
                channel_->UnregisterObserver();
            }
            for (auto& track : remote_video_) {
                track->RemoveSink(this);
            }
            remote_video_.clear();
            peer_->Close();
            channel_ = nullptr;
            peer_    = nullptr;
            video_   = nullptr;
        });
    }
    factory_ = nullptr;
    audio_   = nullptr;

    /*
     * Join native workers before destroying storage used by their observers.
     */
    signaling_.reset();
    worker_.reset();
    network_.reset();
}

/**
 * @brief Read native connection progress without waiting on a worker.
 * @return Last reported transport state.
 */
State Peer::GetState() const noexcept {
    return state_.load(std::memory_order_relaxed);
}

/**
 * @brief Translate native state changes for the owning thread.
 * @param state Latest WebRTC peer state.
 */
void Peer::OnConnectionChange(webrtc::PeerConnectionInterface::PeerConnectionState state) {
    using Native = webrtc::PeerConnectionInterface::PeerConnectionState;
    State current;
    switch (state) {
    case Native::kNew:          current = State::NEW; break;
    case Native::kConnecting:   current = State::CONNECTING; break;
    case Native::kConnected:    current = State::CONNECTED; break;
    case Native::kDisconnected: current = State::DISCONNECTED; break;
    case Native::kFailed:       current = State::FAILED; break;
    case Native::kClosed:       current = State::CLOSED; break;
    default:                    return;
    }
    if (state_.exchange(current) != current) {
        NotifyTransportChange();
        if (options_.on_state_) {
            options_.on_state_(current);
        }
    }
}

/**
 * @brief Signal a change without reentering the native data channel on its observer thread.
 */
void Peer::NotifyTransportChange() {
    std::lock_guard lock(mutex_);
    ++transport_revision_;
    transport_changed_.notify_all();
}

}
