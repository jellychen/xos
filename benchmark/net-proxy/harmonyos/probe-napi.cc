/**
 * @file probe-napi.cc
 * @brief Exposes a bounded packet and statistics check to an ArkTS VPN extension.
 */

#include "../udp-probe.h"

#include <cerrno>
#include <chrono>
#include <cstdio>
#include <memory>
#include <new>
#include <utility>

#include <fcntl.h>
#include <unistd.h>

#include <napi/native_api.h>

namespace {

/**
 * @brief Owns the duplicated descriptor and the completion of one ArkTS request.
 */
struct ProbeWork {
    /**
     * @brief Local descriptor, transferred to VirtualNetwork by the worker.
     */
    int descriptor_ = -1;

    /**
     * @brief Deferred for reporting the worker's result to ArkTS.
     */
    napi_deferred deferred_ = nullptr;

    /**
     * @brief Work item owned until completion publication.
     */
    napi_async_work work_ = nullptr;

    /**
     * @brief First native error reported by the worker.
     */
    std::error_code result_;

    /**
     * @brief Close a duplicate left behind when setup or queueing fails.
     */
    ~ProbeWork() {
        if (descriptor_ >= 0) {
            static_cast<void>(close(descriptor_));
        }
    }
};

/**
 * @brief Move the duplicate into the device and reflect only the acceptance datagram.
 * @param env JavaScript environment, unused on the worker.
 * @param data Request state retained until completion.
 */
void Execute(napi_env env, void* data) noexcept {
    static_cast<void>(env);
    auto& state = *static_cast<ProbeWork*>(data);
    try {
        auto device = XOS::NetProxy::AsyncVirtualNetwork::AdoptDescriptor(
            std::exchange(state.descriptor_, -1), "HarmonyOS VPN");
        if (!device) {
            state.result_ = device.GetError();
            return;
        }
        const auto result = XOS::NetProxy::Benchmark::ReflectUdpProbe(
            device.GetValue(), XOS::Common::Deadline::After(std::chrono::seconds(12)));
        if (!result) {
            state.result_ = result.GetError();
        }
    } catch (const std::bad_alloc&) {
        state.result_ = std::make_error_code(std::errc::not_enough_memory);
    }
}

/**
 * @brief Report a native error with its original category and numeric value.
 * @param env Owning JavaScript environment on the ArkTS thread.
 * @param deferred Deferred representing the request.
 * @param error Portable or native error returned by the probe.
 */
void Reject(napi_env env, napi_deferred deferred, const std::error_code& error) noexcept {
    char code[96]{};
    std::snprintf(code, sizeof(code), "%s:%d", error.category().name(), error.value());
    napi_value errorCode = nullptr;
    napi_value message   = nullptr;
    napi_value failure   = nullptr;
    if (napi_create_string_utf8(env, code, NAPI_AUTO_LENGTH, &errorCode) == napi_ok &&
        napi_create_string_utf8(
            env, "VPN packet or traffic check failed", NAPI_AUTO_LENGTH, &message) == napi_ok &&
        napi_create_error(env, errorCode, message, &failure) == napi_ok) {
        static_cast<void>(napi_reject_deferred(env, deferred, failure));
    }
}

/**
 * @brief Settle the Promise after the worker releases the TUN descriptor.
 * @param env Owning JavaScript environment on the ArkTS thread.
 * @param status Worker completion status supplied by the runtime.
 * @param data Request state transferred back to this callback.
 */
void Complete(napi_env env, napi_status status, void* data) noexcept {
    const std::unique_ptr<ProbeWork> state(static_cast<ProbeWork*>(data));
    if (status != napi_ok || state->result_) {
        Reject(
            env,
            state->deferred_,
            state->result_ ? state->result_ : std::make_error_code(std::errc::operation_canceled));
    } else {
        napi_value undefined = nullptr;
        if (napi_get_undefined(env, &undefined) == napi_ok) {
            static_cast<void>(napi_resolve_deferred(env, state->deferred_, undefined));
        }
    }
    static_cast<void>(napi_delete_async_work(env, state->work_));
}

/**
 * @brief Start a worker that owns a duplicate of the VPN service descriptor.
 * @param env Current JavaScript environment.
 * @param info Callback arguments containing the borrowed service descriptor.
 * @return A Promise or null after reporting an invalid invocation.
 */
napi_value Reflect(napi_env env, napi_callback_info info) {
    napi_value argument      = nullptr;
    size_t     argumentCount = 1;
    int32_t    source        = -1;
    if (napi_get_cb_info(env, info, &argumentCount, &argument, nullptr, nullptr) != napi_ok ||
        argumentCount != 1 || napi_get_value_int32(env, argument, &source) != napi_ok ||
        source < 0) {
        static_cast<void>(napi_throw_type_error(env, "EINVAL", "A VPN descriptor is required"));
        return nullptr;
    }
    napi_deferred deferred = nullptr;
    napi_value    promise  = nullptr;
    if (napi_create_promise(env, &deferred, &promise) != napi_ok) {
        return nullptr;
    }
    auto state = std::unique_ptr<ProbeWork>(new (std::nothrow) ProbeWork);
    if (!state) {
        Reject(env, deferred, std::make_error_code(std::errc::not_enough_memory));
        return promise;
    }
    state->deferred_   = deferred;
    state->descriptor_ = fcntl(source, F_DUPFD_CLOEXEC, 0);
    if (state->descriptor_ < 0) {
        Reject(env, deferred, {errno, std::generic_category()});
        return promise;
    }

    napi_value resource = nullptr;
    if (napi_create_string_utf8(env, "XOS VPN packet check", NAPI_AUTO_LENGTH, &resource) !=
            napi_ok ||
        napi_create_async_work(
            env, nullptr, resource, Execute, Complete, state.get(), &state->work_) != napi_ok) {
        Reject(env, deferred, std::make_error_code(std::errc::io_error));
        return promise;
    }
    if (napi_queue_async_work(env, state->work_) != napi_ok) {
        static_cast<void>(napi_delete_async_work(env, state->work_));
        Reject(env, deferred, std::make_error_code(std::errc::resource_unavailable_try_again));
        return promise;
    }
    static_cast<void>(state.release());
    return promise;
}

/**
 * @brief Export the Promise-based packet fixture.
 * @param env Current JavaScript environment.
 * @param exports Module exports object.
 * @return The module exports after installing the native entry point.
 */
napi_value Register(napi_env env, napi_value exports) {
    const napi_property_descriptor function{
        "reflect", nullptr, Reflect, nullptr, nullptr, nullptr, napi_default, nullptr};
    return napi_define_properties(env, exports, 1, &function) == napi_ok ? exports : nullptr;
}

/**
 * @brief OpenHarmony module record retained for the runtime.
 */
napi_module kModule{
    .nm_version       = 1,
    .nm_flags         = 0,
    .nm_filename      = nullptr,
    .nm_register_func = Register,
    .nm_modname       = "xos_net_proxy_smoke",
    .nm_priv          = nullptr,
    .reserved         = {},
};

}  // namespace

/**
 * @brief Register the module when ArkTS loads the shared library.
 */
extern "C" __attribute__((constructor)) void RegisterXosNetProxySmoke() {
    napi_module_register(&kModule);
}
