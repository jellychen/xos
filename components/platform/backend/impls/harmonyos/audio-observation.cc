/**
 * @file audio-observation.cc
 * @brief Reads HarmonyOS media volume and attaches its native change callback.
 */

#include "observation.h"
#include "../../status-internal.h"

#include <cmath>
#include <mutex>

namespace XOS::Platform::Internal {
namespace {

struct OH_AudioVolumeManager;

constexpr int kMusicUsage = 1;  // AUDIOSTREAM_USAGE_MUSIC in native_audiostream_base.h.

/**
 * @brief Resolves AudioKit media volume functions on supported runtime versions.
 */
struct HarmonyAudioApi {
    /**
     * @brief Resolves media volume and callback APIs provided by the HarmonyOS runtime.
     */
    HarmonyAudioApi() {
        if (library_) {
            manager_ =
                reinterpret_cast<Manager>(dlsym(library_, "OH_AudioManager_GetAudioVolumeManager"));
            read_ = reinterpret_cast<ReadVolume>(
                dlsym(library_, "OH_AudioVolumeManager_GetVolumeByUsage"));
            min_ = reinterpret_cast<ReadVolume>(
                dlsym(library_, "OH_AudioVolumeManager_GetMinVolumeByUsage"));
            max_ = reinterpret_cast<ReadVolume>(
                dlsym(library_, "OH_AudioVolumeManager_GetMaxVolumeByUsage"));
            mute_ =
                reinterpret_cast<ReadMute>(dlsym(library_, "OH_AudioVolumeManager_IsMuteByUsage"));
        }
    }

    using Manager         = int (*)(OH_AudioVolumeManager**);
    using ReadVolume      = int (*)(OH_AudioVolumeManager*, int, std::int32_t*);
    using ReadMute        = int (*)(OH_AudioVolumeManager*, int, bool*);
    using Callback        = void (*)(void*, int, std::int32_t, bool);
    using Register        = int (*)(OH_AudioVolumeManager*, int, Callback, void*);
    using Unregister      = int (*)(OH_AudioVolumeManager*, Callback);
    void*      library_   = dlopen("libohaudio.so", RTLD_NOW | RTLD_LOCAL);
    Manager    manager_   = nullptr;
    ReadVolume read_      = nullptr;
    ReadVolume min_       = nullptr;
    ReadVolume max_       = nullptr;
    ReadMute   mute_      = nullptr;
    Register   subscribe_ = HarmonySymbol<Register>(
        library_,
        "OH_AudioVolumeManager_RegisterStreamVolumeChangeCallback");
    Unregister unsubscribe_ = HarmonySymbol<Unregister>(
        library_,
        "OH_AudioVolumeManager_UnregisterStreamVolumeChangeCallback");
};

/**
 * @brief Returns the process-lifetime symbol table for AudioKit.
 * @return The process-lifetime AudioKit function table.
 */
const HarmonyAudioApi& AudioApi() {
    // A detached status worker can still read or unregister during static destruction.
    static const auto* const api = new HarmonyAudioApi;
    return *api;
}

/**
 * @brief Wakes media volume subscriptions without calling application code inside AudioKit.
 */
void HarmonyVolumeChanged(void*, int, std::int32_t, bool) {
    PublishStatusSignal(StatusTopic::AUDIO);
}

/**
 * @brief Keeps the process-wide volume registration alive for one status worker.
 */
class HarmonyAudioObservation final {
public:

    /**
     * @brief Attaches a worker to the native volume callback.
     * @param signal Worker wake callback.
     * @return True when a native registration is active.
     */
    bool Start(SignalStatus signal) {
        const auto& api = AudioApi();
        if (!api.manager_ || !api.subscribe_ || !api.unsubscribe_) {
            return false;
        }
        listener_ = ListenForStatusSignals(StatusTopic::AUDIO, std::move(signal));
        std::lock_guard lock(mutex_);
        if (!users_) {
            OH_AudioVolumeManager* output = nullptr;
            if (api.manager_(&output) != 0 || !output ||
                api.subscribe_(output, kMusicUsage, HarmonyVolumeChanged, nullptr) != 0) {
                return false;
            }
            manager_ = output;
        }
        ++users_;
        active_ = true;
        return true;
    }

    /**
     * @brief Removes the native callback once the final worker is released.
     */
    ~HarmonyAudioObservation() {
        if (!active_) {
            return;
        }
        std::lock_guard lock(mutex_);
        if (--users_ == 0) {
            AudioApi().unsubscribe_(manager_, HarmonyVolumeChanged);
            manager_ = nullptr;
        }
    }

private:

    // The mutex serializes registration, the manager identifies its owner, and users counts leases.
    static inline std::mutex             mutex_;
    static inline OH_AudioVolumeManager* manager_ = nullptr;
    static inline unsigned               users_   = 0;

    // The relay wakes this worker while active records its lease on the native callback.
    std::shared_ptr<void> listener_;
    bool                  active_ = false;
};

}  // namespace

/**
 * @brief Checks the AudioKit symbols needed to obtain a media volume snapshot.
 * @return True when the current runtime exposes the reader.
 */
bool HasHarmonyAudioReader() {
    const auto& api = AudioApi();
    return api.manager_ && api.read_ && api.min_ && api.max_;
}

/**
 * @brief Reads media stream volume and optional mute state.
 * @return The current snapshot or an error describing the provider failure.
 */
Result<AudioStatus> HarmonyAudio() {
    const auto& api = AudioApi();
    if (!HasHarmonyAudioReader()) {
        return Unsupported();
    }
    OH_AudioVolumeManager* manager = nullptr;
    if (api.manager_(&manager) != 0 || !manager) {
        return Unavailable("The HarmonyOS audio volume service is unavailable");
    }
    std::int32_t value = 0, minimum = 0, maximum = 0;
    AudioStatus  result;
    if (api.read_(manager, kMusicUsage, &value) == 0 &&
        api.min_(manager, kMusicUsage, &minimum) == 0 &&
        api.max_(manager, kMusicUsage, &maximum) == 0 && maximum > minimum && value >= minimum &&
        value <= maximum) {
        // Widen before subtracting to cover the entire range returned by AudioKit.
        const auto offset      = static_cast<std::int64_t>(value) - minimum;
        const auto range       = static_cast<std::int64_t>(maximum) - minimum;
        result.volume_percent_ = ValidPercent(std::lround(100.0 * offset / range));
    }
    bool mute = false;
    if (api.mute_ && api.mute_(manager, kMusicUsage, &mute) == 0) {
        result.muted_ = mute;
    }
    if (!result.volume_percent_ && !result.muted_) {
        return Unavailable("The HarmonyOS media volume or mute state is unavailable");
    }
    return result;
}

/**
 * @brief Observes HarmonyOS media volume changes.
 * @param signal Callback that marks the subscription ready to refresh.
 * @return Owning token for the native registration, or an empty token when unavailable.
 */
NativeObservation ObserveHarmonyAudio(SignalStatus signal) {
    auto watch = std::make_shared<HarmonyAudioObservation>();
    if (!watch->Start(std::move(signal))) {
        return {};
    }
    return {ObservationSource::NATIVE_AND_SAMPLED, std::move(watch)};
}

/**
 * @brief Checks whether the AudioKit callback entry points can be loaded.
 * @return True when both register and unregister are present.
 */
bool HasHarmonyAudioEvents() {
    return AudioApi().subscribe_ && AudioApi().unsubscribe_;
}

}  // namespace XOS::Platform::Internal
