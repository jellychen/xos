/**
 * @file android-backend.cc
 * @brief Bridges native Bluetooth operations to the Android SDK host through JNI.
 */

#include "android-host.h"

#include "../native.h"
#include "../notification-queue.h"
#include "packet-reader.h"

#include <iterator>
#include <limits>
#include <map>

namespace XOS::Bluetooth {
namespace {

/**
 * @brief Request identifiers shared with the Java host's operation dispatcher.
 */
enum class Request : jint {
    /**
     * @brief Reads adapter state without scanning.
     */
    STATUS,
    /**
     * @brief Scans for LE devices for a bounded period.
     */
    SCAN,
    /**
     * @brief Connects to a discovered peripheral.
     */
    CONNECT,
    /**
     * @brief Releases the native GATT client.
     */
    DISCONNECT,
    /**
     * @brief Reads the discovered GATT tree.
     */
    SERVICES,
    /**
     * @brief Reads a characteristic value.
     */
    READ,
    /**
     * @brief Writes a characteristic value.
     */
    WRITE,
    /**
     * @brief Changes a characteristic's notification configuration.
     */
    NOTIFY,
};

/**
 * @brief Process-lifetime host binding and per-client callback registry.
 */
struct AndroidRuntime {
    /**
     * @brief Protects host initialization and callback routes.
     */
    std::mutex mutex_;
    /**
     * @brief Java VM, application context, host class and cached methods.
     */
    JavaVM*   vm_      = nullptr;
    jobject   context_ = nullptr;
    jclass    host_    = nullptr;
    jmethodID create_  = nullptr;
    jmethodID run_     = nullptr;
    /**
     * @brief Unique client tokens and their independently retained notification sinks.
     */
    jlong                                                     next_token_ = 1;
    std::map<jlong, std::weak_ptr<Detail::NotificationQueue>> sinks_;
};

/**
 * @brief Gets the process binding without scheduling JNI calls during static teardown.
 * @return Process-owned runtime state.
 */
AndroidRuntime& Runtime() {
    static auto* const runtime = new AndroidRuntime;
    return *runtime;
}

/**
 * @brief Retrieves the shared event sink registered for a host callback.
 * @param token Java host's opaque native client token.
 * @return Current sink or null after client teardown.
 */
std::shared_ptr<Detail::NotificationQueue> Sink(jlong token) {
    auto&                 runtime = Runtime();
    const std::lock_guard lock(runtime.mutex_);
    const auto            found = runtime.sinks_.find(token);
    return found == runtime.sinks_.end() ? nullptr : found->second.lock();
}

/**
 * @brief Checks and clears a pending Java exception before reusing the environment.
 * @param env Attached thread's JNI environment.
 * @return Whether a Java exception was pending.
 */
bool ClearException(JNIEnv* env) {
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return true;
    }
    return false;
}

/**
 * @brief Copies a returned Java byte array to native-owned storage.
 * @param env Environment for the attached thread.
 * @param input Byte array borrowed for this call.
 * @return Owned bytes, possibly empty.
 */
Bytes CopyBytes(JNIEnv* env, jbyteArray input) {
    if (!input) {
        return {};
    }
    const jsize size = env->GetArrayLength(input);
    Bytes       bytes(static_cast<std::size_t>(size));
    if (size) {
        env->GetByteArrayRegion(input, 0, size, reinterpret_cast<jbyte*>(bytes.data()));
    }
    return bytes;
}

/**
 * @brief Copies an ASCII Java UUID string into C++ storage.
 * @param env Callback thread's JNI environment.
 * @param value Borrowed UUID string.
 * @return Owned UUID or empty if JNI could not read it.
 */
std::string CopyUuid(JNIEnv* env, jstring value) {
    const char* utf8 = env->GetStringUTFChars(value, nullptr);
    if (!utf8) {
        (void)ClearException(env);
        return {};
    }
    const auto release = [&](const char* text) { env->ReleaseStringUTFChars(value, text); };
    const std::unique_ptr<const char, decltype(release)> guard(utf8, release);
    return utf8;
}

/**
 * @brief Starts or ends delivery for the current connection from Java.
 * @param env JNI environment supplied by Java.
 * @param host Class on which the static method was invoked.
 * @param token Client key used for callback routing.
 * @param connected Whether the GATT link completed service discovery.
 */
void JNICALL LinkChanged(JNIEnv* env, jclass host, jlong token, jboolean connected) noexcept {
    (void)env;
    (void)host;
    try {
        if (auto sink = Sink(token)) {
            if (connected) {
                sink->Begin();
            } else {
                sink->End();
            }
        }
    } catch (...) {
        // JNI callbacks cannot propagate C++ exceptions.
    }
}

/**
 * @brief Copies one Java GATT update to the native notification queue.
 * @param env Callback thread's JNI environment.
 * @param host Java class declaring this native method.
 * @param token Client key used for callback routing.
 * @param service Canonical service UUID.
 * @param characteristic Canonical characteristic UUID.
 * @param value Native Java byte array of the characteristic data.
 */
void JNICALL NotifyValue(
    JNIEnv*    env,
    jclass     host,
    jlong      token,
    jstring    service,
    jstring    characteristic,
    jbyteArray value) noexcept {
    (void)host;
    try {
        if (auto sink = Sink(token)) {
            auto bytes = CopyBytes(env, value);
            if (!ClearException(env)) {
                sink->Push(
                    {CopyUuid(env, service), CopyUuid(env, characteristic), std::move(bytes)});
            }
        }
    } catch (...) {
        (void)ClearException(env);
    }
}

/**
 * @brief Attaches a native thread using the platform's JNI C++ wrapper signature.
 * @tparam VM Java VM wrapper type from the selected SDK.
 * @param vm VM that owns the current process.
 * @param env Receives the newly attached environment.
 * @return JNI attachment status.
 */
template <typename VM>
jint Attach(VM* vm, JNIEnv** env) {
    if constexpr (requires { vm->AttachCurrentThread(env, nullptr); }) {
        return vm->AttachCurrentThread(env, nullptr);
    } else {
        return vm->AttachCurrentThread(reinterpret_cast<void**>(env), nullptr);
    }
}

/**
 * @brief Attaches native threads on demand and owns the JNI local reference frame.
 * @tparam F Native function accepting this thread's JNI environment.
 * @param vm Java VM retained for the application's lifetime.
 * @param operation Native operation that creates temporary Java references.
 * @return Operation result or an attach or JNI failure.
 */
template <typename F>
auto WithEnv(JavaVM* vm, F&& operation) -> std::invoke_result_t<F, JNIEnv*> {
    if (!vm) {
        return Error::UNSUPPORTED;
    }
    JNIEnv*    env   = nullptr;
    const jint state = vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6);
    if (state == JNI_EDETACHED) {
        if (Attach(vm, &env) != JNI_OK) {
            return Error::SYSTEM_ERROR;
        }
    } else if (state != JNI_OK) {
        return Error::SYSTEM_ERROR;
    }
    const auto detach = [](JavaVM* owned) { owned->DetachCurrentThread(); };
    const std::unique_ptr<JavaVM, decltype(detach)> attachment(
        state == JNI_EDETACHED ? vm : nullptr, detach);
    if (env->PushLocalFrame(16) < 0) {
        (void)ClearException(env);
        return Error::SYSTEM_ERROR;
    }
    const auto pop = [](JNIEnv* frame) { frame->PopLocalFrame(nullptr); };
    const std::unique_ptr<JNIEnv, decltype(pop)> frame(env, pop);
    return operation(env);
}

/**
 * @brief Implements the portable Bluetooth backend using a Java BluetoothHost session.
 */
class AndroidBackend final : public Backend {
public:

    /**
     * @brief Allocates an independent callback key without calling the Java host.
     */
    AndroidBackend() {
        auto&                 runtime = Runtime();
        const std::lock_guard lock(runtime.mutex_);
        token_ = runtime.next_token_++;
        runtime.sinks_.emplace(token_, NotificationSink());
    }

    /**
     * @brief Stops the Java client and releases its JNI reference.
     */
    ~AndroidBackend() override {
        if (host_) {
            (void)WithEnv(vm_, [&](JNIEnv* env) -> Action {
                (void)env->CallObjectMethod(
                    host_,
                    Runtime().run_,
                    static_cast<jint>(Request::DISCONNECT),
                    nullptr,
                    nullptr,
                    nullptr,
                    0);
                (void)ClearException(env);
                env->DeleteGlobalRef(host_);
                return std::monostate{};
            });
        }
        auto&                 runtime = Runtime();
        const std::lock_guard lock(runtime.mutex_);
        runtime.sinks_.erase(token_);
    }

    /**
     * @brief Reads hardware, radio and runtime permission state from the Java host.
     * @return A portable adapter status or an initialization error.
     */
    Result<AdapterStatus> GetStatus() override {
        auto reply = Run(Request::STATUS);
        if (!reply) {
            return reply.GetError();
        }
        Detail::PacketReader reader(reply.Value());
        return AdapterStatus{
            static_cast<Presence>(reader.Byte()),
            static_cast<Power>(reader.Byte()),
            static_cast<Access>(reader.Byte())};
    }

    /**
     * @brief Scans for advertisements through the Android Bluetooth stack.
     * @param duration Scan window in milliseconds.
     * @return Discovered devices or a permission or adapter error.
     */
    Result<std::vector<Device>> Scan(std::chrono::milliseconds duration) override {
        auto reply = Run(Request::SCAN, {}, {}, {}, static_cast<jint>(duration.count()));
        if (!reply) {
            return reply.GetError();
        }
        Detail::PacketReader reader(reply.Value());
        const auto           size = reader.Count();
        std::vector<Device>  devices;
        devices.reserve(size);
        for (std::size_t index = 0; index < size; ++index) {
            Device device{
                .id_                  = reader.Text(),
                .name_                = reader.Text(),
                .rssi_                = reader.Integer(),
                .advertised_services_ = {}};
            const auto count = reader.Count();
            for (std::size_t service = 0; service < count; ++service) {
                device.advertised_services_.push_back(reader.Text());
            }
            devices.push_back(std::move(device));
        }
        return devices;
    }

    /**
     * @brief Opens a GATT session to a previously observed device.
     * @param deviceId Identifier supplied by the scan.
     * @return Successful connection and service discovery or the Android failure.
     */
    Action Connect(const std::string& deviceId) override {
        return AsAction(Run(Request::CONNECT, deviceId));
    }

    /**
     * @brief Closes this client's Android GATT registration.
     * @return Local disconnect result.
     */
    Action Disconnect() override {
        return AsAction(Run(Request::DISCONNECT));
    }

    /**
     * @brief Reads Android's discovered GATT tree.
     * @return Remote services or a disconnect error.
     */
    Result<std::vector<Service>> GetServices() override {
        auto reply = Run(Request::SERVICES);
        if (!reply) {
            return reply.GetError();
        }
        Detail::PacketReader reader(reply.Value());
        const auto           size = reader.Count();
        std::vector<Service> services;
        services.reserve(size);
        for (std::size_t index = 0; index < size; ++index) {
            Service    service{.uuid_ = reader.Text(), .characteristics_ = {}};
            const auto count = reader.Count();
            for (std::size_t item = 0; item < count; ++item) {
                auto       uuid  = reader.Text();
                const auto flags = reader.Integer();
                // These masks are the BluetoothGattCharacteristic PROPERTY constants.
                service.characteristics_.push_back(
                    {std::move(uuid),
                     (flags & 0x02) != 0,
                     (flags & 0x08) != 0,
                     (flags & 0x04) != 0,
                     (flags & 0x10) != 0,
                     (flags & 0x20) != 0});
            }
            services.push_back(std::move(service));
        }
        return services;
    }

    /**
     * @brief Reads a GATT characteristic through Android's native Bluetooth service.
     * @param serviceUuid Canonical containing service UUID.
     * @param characteristicUuid Canonical characteristic UUID.
     * @return Owned characteristic payload or Android failure.
     */
    Result<Bytes> Read(std::string_view serviceUuid, std::string_view characteristicUuid) override {
        auto reply = Run(Request::READ, serviceUuid, characteristicUuid);
        if (!reply) {
            return reply.GetError();
        }
        return Detail::PacketReader(reply.Value()).Value();
    }

    /**
     * @brief Writes a remote characteristic using the requested acknowledgment mode.
     * @param serviceUuid Canonical containing service UUID.
     * @param characteristicUuid Canonical characteristic UUID.
     * @param value Borrowed write bytes.
     * @param mode Desired write mode.
     * @return Write result.
     */
    Action Write(
        std::string_view              serviceUuid,
        std::string_view              characteristicUuid,
        std::span<const std::uint8_t> value,
        WriteMode                     mode) override {
        return AsAction(
            Run(Request::WRITE,
                serviceUuid,
                characteristicUuid,
                value,
                mode == WriteMode::WITH_RESPONSE ? 0 : 1));
    }

    /**
     * @brief Changes the native notification configuration descriptor.
     * @param serviceUuid Canonical containing service UUID.
     * @param characteristicUuid Canonical characteristic UUID.
     * @param enabled Whether to receive updates for this characteristic.
     * @return Subscription result.
     */
    Action SetNotifications(
        std::string_view serviceUuid,
        std::string_view characteristicUuid,
        bool             enabled) override {
        return AsAction(Run(Request::NOTIFY, serviceUuid, characteristicUuid, {}, enabled ? 1 : 0));
    }

private:

    /**
     * @brief Converts an empty Java reply to a portable action result.
     * @param result Reply to inspect.
     * @return Success or the Java host's portable error.
     */
    static Action AsAction(const Result<Bytes>& result) {
        return result ? Action(std::monostate{}) : Action(result.GetError());
    }

    /**
     * @brief Calls the Java host and splits its result code from the reply bytes.
     * @param request Operation selector used by the SDK host.
     * @param first Optional first UUID or scan ID.
     * @param second Optional second UUID.
     * @param input Borrowed write data.
     * @param option Scan duration, write mode or subscription flag.
     * @return Owned reply data or the portable request failure.
     */
    Result<Bytes> Run(
        Request                       request,
        std::string_view              first  = {},
        std::string_view              second = {},
        std::span<const std::uint8_t> input  = {},
        jint                          option = 0) {
        if (input.size() > static_cast<std::size_t>(std::numeric_limits<jsize>::max())) {
            return Error::INVALID_ARGUMENT;
        }
        auto& runtime = Runtime();
        {
            const std::lock_guard lock(runtime.mutex_);
            vm_ = runtime.vm_;
        }
        return WithEnv(vm_, [&](JNIEnv* env) -> Result<Bytes> {
            if (!host_) {
                const auto local =
                    env->NewObject(runtime.host_, runtime.create_, runtime.context_, token_);
                if (ClearException(env) || !local) {
                    return Error::SYSTEM_ERROR;
                }
                host_ = env->NewGlobalRef(local);
                if (ClearException(env) || !host_) {
                    return Error::SYSTEM_ERROR;
                }
            }
            const auto a = first.empty() ? nullptr : env->NewStringUTF(std::string(first).c_str());
            if (ClearException(env)) {
                return Error::SYSTEM_ERROR;
            }
            const auto b =
                second.empty() ? nullptr : env->NewStringUTF(std::string(second).c_str());
            if (ClearException(env)) {
                return Error::SYSTEM_ERROR;
            }
            jbyteArray data = nullptr;
            if (request == Request::WRITE) {
                data = env->NewByteArray(static_cast<jsize>(input.size()));
                if (ClearException(env) || !data) {
                    return Error::SYSTEM_ERROR;
                }
                if (!input.empty()) {
                    env->SetByteArrayRegion(
                        data,
                        0,
                        static_cast<jsize>(input.size()),
                        reinterpret_cast<const jbyte*>(input.data()));
                    if (ClearException(env)) {
                        return Error::SYSTEM_ERROR;
                    }
                }
            }
            const auto result = reinterpret_cast<jbyteArray>(env->CallObjectMethod(
                host_, runtime.run_, static_cast<jint>(request), a, b, data, option));
            if (ClearException(env) || !result) {
                return Error::SYSTEM_ERROR;
            }
            auto bytes = CopyBytes(env, result);
            if (ClearException(env) || bytes.empty() ||
                bytes.front() > static_cast<std::uint8_t>(Error::SYSTEM_ERROR)) {
                return Error::SYSTEM_ERROR;
            }
            if (bytes.front() != 0) {
                return static_cast<Error>(bytes.front());
            }
            bytes.erase(bytes.begin());
            return bytes;
        });
    }

    /**
     * @brief Process-defined callback token used by this Java host.
     */
    jlong token_ = 0;
    /**
     * @brief Application VM and owned Java host reference.
     */
    JavaVM* vm_   = nullptr;
    jobject host_ = nullptr;
};

}  // namespace

/**
 * @brief Registers the Android host and retains the application's process-wide context.
 * @param env Java environment from a thread with access to the application class loader.
 * @param context Android Context supplied by the application.
 * @return Binding status or an error when Android classes are missing.
 */
Action InitializeAndroidBluetooth(JNIEnv* env, jobject context) {
    if (!env || !context) {
        return Error::INVALID_ARGUMENT;
    }
    auto&                 runtime = Runtime();
    const std::lock_guard lock(runtime.mutex_);
    if (runtime.vm_) {
        return std::monostate{};
    }
    JavaVM* vm = nullptr;
    if (env->GetJavaVM(&vm) != JNI_OK) {
        return Error::SYSTEM_ERROR;
    }
    return WithEnv(vm, [&](JNIEnv* thread) -> Action {
        const auto type = thread->GetObjectClass(context);
        if (ClearException(thread) || !type) {
            return Error::INVALID_ARGUMENT;
        }
        const auto appContext =
            thread->GetMethodID(type, "getApplicationContext", "()Landroid/content/Context;");
        if (ClearException(thread) || !appContext) {
            return Error::INVALID_ARGUMENT;
        }
        const auto app = thread->CallObjectMethod(context, appContext);
        if (ClearException(thread) || !app) {
            return Error::INVALID_ARGUMENT;
        }
        const auto host = thread->FindClass("org/xos/bluetooth/BluetoothHost");
        if (ClearException(thread) || !host) {
            return Error::UNSUPPORTED;
        }
        const auto create = thread->GetMethodID(host, "<init>", "(Landroid/content/Context;J)V");
        if (ClearException(thread) || !create) {
            return Error::UNSUPPORTED;
        }
        const auto run =
            thread->GetMethodID(host, "Run", "(ILjava/lang/String;Ljava/lang/String;[BI)[B");
        if (ClearException(thread) || !run) {
            return Error::UNSUPPORTED;
        }
        // JNI headers differ in whether native method names are pointers to mutable text.
        char                  linkName[]        = "LinkChanged";
        char                  linkSignature[]   = "(JZ)V";
        char                  notifyName[]      = "NotifyValue";
        char                  notifySignature[] = "(JLjava/lang/String;Ljava/lang/String;[B)V";
        const JNINativeMethod callbacks[]       = {
            {  linkName,   linkSignature, reinterpret_cast<void*>(LinkChanged)},
            {notifyName, notifySignature, reinterpret_cast<void*>(NotifyValue)},
        };
        const auto registered =
            thread->RegisterNatives(host, callbacks, static_cast<jint>(std::size(callbacks)));
        if (ClearException(thread) || registered != JNI_OK) {
            return Error::UNSUPPORTED;
        }
        auto contextRef = thread->NewGlobalRef(app);
        if (ClearException(thread) || !contextRef) {
            return Error::SYSTEM_ERROR;
        }
        auto hostRef = reinterpret_cast<jclass>(thread->NewGlobalRef(host));
        if (ClearException(thread) || !hostRef) {
            thread->DeleteGlobalRef(contextRef);
            return Error::SYSTEM_ERROR;
        }
        runtime.context_ = contextRef;
        runtime.host_    = hostRef;
        runtime.create_  = create;
        runtime.run_     = run;
        runtime.vm_      = vm;
        return std::monostate{};
    });
}

namespace Detail {

/**
 * @brief Creates the Android BLE transport using the installed host binding.
 * @return Owned Android session.
 */
std::unique_ptr<Backend> CreateNativeBackend() {
    return std::make_unique<AndroidBackend>();
}

}  // namespace Detail
}  // namespace XOS::Bluetooth
