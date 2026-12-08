/**
 * @file input-method.cc
 * @brief Reads and observes Windows Text Services Framework keyboard profiles.
 */

#include "input-method.h"
#include "status-error.h"
#include "com-apartment.h"
#include "com-pointer.h"
#include "handle.h"

#include <msctf.h>

#include <atomic>
#include <cstdint>
#include <future>
#include <thread>

namespace XOS::Platform::Internal {
namespace {

/**
 * @brief Creates the profile manager within the caller's initialized COM apartment.
 * @param manager Receives the owned native interface on success.
 * @return COM registration or activation result.
 */
HRESULT OpenProfileManager(ComPointer<ITfInputProcessorProfileMgr>& manager) {
    return CoCreateInstance(
        CLSID_TF_InputProcessorProfiles,
        nullptr,
        CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(&manager.value_));
}

/**
 * @brief Distinguishes a missing TSF implementation from a temporarily inaccessible provider.
 * @param result Result of creating the TSF profile manager.
 * @return True when the class or requested interface is unavailable on this Windows installation.
 */
bool MissingProfileManager(HRESULT result) {
    return result == REGDB_E_CLASSNOTREG || result == E_NOINTERFACE;
}

/**
 * @brief Converts an input processor class or profile GUID to its canonical ASCII form.
 * @param id Native GUID to encode.
 * @return String representation including braces and separators.
 */
std::string EncodeGuid(REFGUID id) {
    wchar_t    text[39]{};
    const auto length = StringFromGUID2(id, text, static_cast<int>(std::size(text)));
    return length > 0 ? std::string(text, text + length - 1) : std::string{};
}

/**
 * @brief Owns an STA message loop and the COM sink for keyboard profile activation.
 */
class WindowsInputMethodObserver final : public ITfInputProcessorProfileActivationSink {
public:

    /**
     * @brief Creates the native sink, starting its message loop before reporting success.
     * @param signal Worker wake callback restricted to this registration.
     * @return Active registration or an empty token on setup failure.
     */
    static std::shared_ptr<WindowsInputMethodObserver> Start(SignalStatus signal) {
        auto observer = std::shared_ptr<WindowsInputMethodObserver>(
            new WindowsInputMethodObserver(std::move(signal)),
            [](WindowsInputMethodObserver* watch) {
                if (watch->thread_.joinable()) {
                    SetEvent(watch->stop_.value_);
                    watch->thread_.join();
                }
                watch->Release();
            });
        if (!observer->stop_.value_) {
            return {};
        }
        std::promise<bool> registration;
        auto               ready = registration.get_future();
        observer->thread_ =
            std::thread([watch = observer.get(), registration = std::move(registration)]() mutable {
                watch->Run(registration);
            });
        return ready.get() ? observer : nullptr;
    }

    /**
     * @brief Exposes the two COM interfaces implemented by this sink.
     * @param id Interface UUID requested by TSF.
     * @param object Storage for the resulting retained interface.
     * @return Native COM query result.
     */
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** object) override {
        if (!object) {
            return E_POINTER;
        }
        *object = nullptr;
        if (id != IID_IUnknown && id != __uuidof(ITfInputProcessorProfileActivationSink)) {
            return E_NOINTERFACE;
        }
        *object = static_cast<ITfInputProcessorProfileActivationSink*>(this);
        AddRef();
        return S_OK;
    }

    /**
     * @brief Retains a COM reference on behalf of the caller.
     * @return Updated reference count.
     */
    ULONG STDMETHODCALLTYPE AddRef() override {
        return ++references_;
    }

    /**
     * @brief Releases one reference and destroys the sink after the final owner leaves.
     * @return Remaining number of references.
     */
    ULONG STDMETHODCALLTYPE Release() override {
        const auto remaining = --references_;
        if (remaining == 0) {
            delete this;
        }
        return remaining;
    }

    /**
     * @brief Wakes the status worker after an active keyboard profile is published.
     * @param category TSF profile category.
     * @param flags Activation flags supplied by TSF.
     * @return Success after acknowledging the notification.
     */
    HRESULT STDMETHODCALLTYPE
    OnActivated(DWORD, LANGID, REFCLSID, REFGUID category, REFGUID, HKL, DWORD flags) override {
        if (category == GUID_TFCAT_TIP_KEYBOARD && (flags & TF_IPSINK_FLAG_ACTIVE) != 0) {
            signal_(StatusSignal::REFRESH);
        }
        return S_OK;
    }

private:

    /**
     * @brief Initializes resources shared by the STA thread and its owner.
     * @param signal Worker wake callback.
     */
    explicit WindowsInputMethodObserver(SignalStatus signal) : signal_(std::move(signal)) {
    }

    /**
     * @brief Installs and removes the TSF registration entirely in its STA.
     * @param registration Reports whether native registration completed.
     */
    void Run(std::promise<bool>& registration) {
        const ComApartment       apartment;
        ComPointer<ITfThreadMgr> manager;
        ComPointer<ITfSource>    source;
        if (FAILED(apartment.initialized_) ||
            FAILED(CoCreateInstance(
                CLSID_TF_ThreadMgr,
                nullptr,
                CLSCTX_INPROC_SERVER,
                IID_PPV_ARGS(&manager.value_))) ||
            FAILED(manager.value_->QueryInterface(IID_PPV_ARGS(&source.value_)))) {
            registration.set_value(false);
            return;
        }
        TfClientId client{};
        if (FAILED(manager.value_->Activate(&client))) {
            registration.set_value(false);
            return;
        }
        DWORD      cookie   = TF_INVALID_COOKIE;
        const bool attached = SUCCEEDED(source.value_->AdviseSink(
            __uuidof(ITfInputProcessorProfileActivationSink), this, &cookie));
        registration.set_value(attached);
        if (attached) {
            while (MsgWaitForMultipleObjects(1, &stop_.value_, FALSE, INFINITE, QS_ALLINPUT) ==
                   WAIT_OBJECT_0 + 1) {
                MSG message{};
                while (WaitForSingleObject(stop_.value_, 0) == WAIT_TIMEOUT &&
                       PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
                    DispatchMessageW(&message);
                }
            }
            source.value_->UnadviseSink(cookie);
        }
        manager.value_->Deactivate();
    }

    /**
     * @brief Native COM references, including the initial owning registration lease.
     */
    std::atomic<ULONG> references_{1};
    /**
     * @brief Prevents cancellation from depending on the STA message queue being idle.
     */
    const Handle stop_{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    /**
     * @brief The worker callback runs only while a native sink reference exists.
     */
    const SignalStatus signal_;
    /**
     * @brief The message loop is joined before the registration lease is released.
     */
    std::thread thread_;
};

}  // namespace

/**
 * @brief Checks the native COM class without querying or listening to input state.
 * @return False only on systems without the TSF profile manager interface.
 */
bool HasWindowsInputMethodProvider() {
    const ComApartment apartment;
    if (FAILED(apartment.initialized_) && apartment.initialized_ != RPC_E_CHANGED_MODE) {
        return true;
    }
    ComPointer<ITfInputProcessorProfileMgr> manager;
    return !MissingProfileManager(OpenProfileManager(manager));
}

/**
 * @brief Identifies input processors and ordinary layouts from their complete TSF profile.
 * @return The current keyboard profile or its native failure.
 */
Result<InputMethodStatus> ReadWindowsInputMethod() {
    const ComApartment apartment;
    if (FAILED(apartment.initialized_) && apartment.initialized_ != RPC_E_CHANGED_MODE) {
        return WindowsStatusError(apartment.initialized_);
    }
    ComPointer<ITfInputProcessorProfileMgr> manager;
    const auto                              created = OpenProfileManager(manager);
    if (MissingProfileManager(created)) {
        return Unsupported();
    }
    if (FAILED(created)) {
        return WindowsStatusError(created);
    }

    TF_INPUTPROCESSORPROFILE profile{};
    const auto read = manager.value_->GetActiveProfile(GUID_TFCAT_TIP_KEYBOARD, &profile);
    if (read == S_FALSE) {
        return Unavailable("There is no active Windows keyboard profile");
    }
    if (FAILED(read)) {
        return WindowsStatusError(read);
    }
    if (profile.dwProfileType == TF_PROFILETYPE_INPUTPROCESSOR) {
        return InputMethodStatus{
            .id_ = "tsf:" + std::to_string(profile.langid) + ":" + EncodeGuid(profile.clsid) + ":" +
                   EncodeGuid(profile.guidProfile)};
    }
    if (profile.dwProfileType == TF_PROFILETYPE_KEYBOARDLAYOUT && profile.hkl) {
        return InputMethodStatus{
            .id_ = "layout:" + std::to_string(reinterpret_cast<std::uintptr_t>(profile.hkl))};
    }
    return Unavailable("Windows returned an unidentified keyboard profile");
}

/**
 * @brief Registers for input profile activation with periodic reconciliation.
 * @param signal Callback that marks the owning subscription ready to refresh.
 * @return Owning registration or an empty token when TSF is unavailable.
 */
NativeObservation ObserveWindowsInputMethod(SignalStatus signal) {
    auto observer = WindowsInputMethodObserver::Start(std::move(signal));
    return observer ? NativeObservation{ObservationSource::NATIVE_AND_SAMPLED, std::move(observer)}
                    : NativeObservation{};
}

}  // namespace XOS::Platform::Internal
