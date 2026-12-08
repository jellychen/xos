/**
 * @file bridge.cc
 * @brief Checks the installed Android adapter while an emulator performs real input method
 * switches.
 */

#include <platform/adapter.h>

#include <android/log.h>
#include <jni.h>

#include <chrono>
#include <condition_variable>
#include <future>
#include <mutex>
#include <stdexcept>

namespace {

using namespace XOS::Platform;
using namespace std::chrono_literals;

/**
 * @brief Dedicated logcat tag read by the emulator test driver.
 */
constexpr char kLogTag[] = "NxrInputMethod";

/**
 * @brief Copies an input method component name supplied by the Android host.
 * @param env Current JNI environment.
 * @param value Java component identifier.
 * @return Nonempty component name or an empty value on bridge failure.
 */
std::string CopyIdentifier(JNIEnv* env, jstring value) {
    const auto* chars = value ? env->GetStringUTFChars(value, nullptr) : nullptr;
    if (!chars) {
        return {};
    }
    std::string id(chars);
    env->ReleaseStringUTFChars(value, chars);
    return id;
}

/**
 * @brief Verifies a no-focus clipboard subscriber receives an honest availability event.
 * @param backend Platform backend running in the windowless probe service.
 */
void CheckRestrictedClipboard(const Backend& backend) {
    const auto capability = backend.Query(StatusTopic::CLIPBOARD, StatusOperation::SUBSCRIBE);
    if (capability.availability_ != Availability::UNAVAILABLE) {
        throw std::runtime_error("background clipboard advertised unverifiable metadata");
    }
    std::promise<bool> initial;
    auto               received = initial.get_future();
    auto               watch =
        std::get<StatusSubscription>(backend.SubscribeClipboard([&](const StatusEvent& event) {
            if (event.reason_ == StatusEventReason::INITIAL) {
                const auto* error = std::get_if<Error>(&event.current_);
                initial.set_value(error && error->code_ == ErrorCode::UNAVAILABLE);
            }
        }));
    if (received.wait_for(3s) != std::future_status::ready || !received.get() ||
        !watch.CancelAndWait(2s)) {
        throw std::runtime_error(
            "background clipboard observer did not report unavailable and drain");
    }
}

/**
 * @brief Compares the actual native callbacks for the baseline, switch and restoration.
 * @param original Component originally returned by Android Settings.
 * @param alternate Component the emulator test driver selects temporarily.
 * @param clipboardRestricted True when Android restricts background clipboard metadata.
 */
void CheckSelection(
    const std::string& original,
    const std::string& alternate,
    bool               clipboardRestricted) {
    const auto backend = CreateBackend();
    if (original.empty() || alternate.empty() || original == alternate ||
        backend->GetInputMethod() !=
            Result<InputMethodStatus>(InputMethodStatus{.id_ = original})) {
        throw std::runtime_error("initial backend read disagreed with Android Settings");
    }
    if (clipboardRestricted) {
        CheckRestrictedClipboard(*backend);
    }

    std::mutex               mutex;
    std::condition_variable  ready;
    std::vector<StatusEvent> events;
    auto                     watch = std::get<StatusSubscription>(backend->SubscribeInputMethod(
        [&](const StatusEvent& event) {
            std::lock_guard lock(mutex);
            events.push_back(event);
            ready.notify_all();
        },
        {.interval_ = std::chrono::milliseconds::max()}));

    const auto verify = [&](std::size_t        index,
                            const std::string& currentId,
                            const std::string& previousId) {
        std::unique_lock lock(mutex);
        if (!ready.wait_for(lock, 15s, [&] { return events.size() > index; })) {
            throw std::runtime_error("input method change did not produce a native callback");
        }
        const auto& event = events.at(index);
        const auto  value = Result<StatusValue>(StatusValue(InputMethodStatus{.id_ = currentId}));
        const auto  previous = index == 0 ? std::nullopt
                                          : std::optional<Result<StatusValue>>(
                                               StatusValue(InputMethodStatus{.id_ = previousId}));
        if (event.topic_ != StatusTopic::INPUT_METHOD || event.sequence_ != index + 1 ||
            event.source_ != ObservationSource::NATIVE_AND_SAMPLED || event.current_ != value ||
            event.previous_ != previous ||
            event.reason_ !=
                (index == 0 ? StatusEventReason::INITIAL : StatusEventReason::CHANGED)) {
            throw std::runtime_error("input method callback differed from the selected component");
        }
    };

    verify(0, original, "");
    __android_log_write(ANDROID_LOG_INFO, kLogTag, "READY");
    verify(1, alternate, original);
    __android_log_write(ANDROID_LOG_INFO, kLogTag, "SWITCHED");
    verify(2, original, alternate);
    if (!watch.CancelAndWait(2s)) {
        throw std::runtime_error("the native input method observer did not drain");
    }
    __android_log_write(ANDROID_LOG_INFO, kLogTag, "PASS");
}

}  // namespace

/**
 * @brief Runs the native SDK input method integration from a windowless test service.
 * @param env Native Java environment on the service worker.
 * @param original System-selected component read by the test service.
 * @param alternate Test input method component.
 * @param clipboardRestricted True when Android restricts clipboard metadata to the focused app or
 * IME.
 */
extern "C" JNIEXPORT void JNICALL Java_org_nxr_platform_imeprobe_InputMethodProbeService_check(
    JNIEnv* env,
    jclass,
    jstring  original,
    jstring  alternate,
    jboolean clipboardRestricted) {
    try {
        CheckSelection(
            CopyIdentifier(env, original),
            CopyIdentifier(env, alternate),
            clipboardRestricted == JNI_TRUE);
    } catch (const std::exception& error) {
        const std::string message = std::string("FAIL ") + error.what();
        __android_log_write(ANDROID_LOG_ERROR, kLogTag, message.c_str());
    }
}
