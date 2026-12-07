/**
 * @file host-probe.cc
 * @brief Runs the host regression from a Node-API environment on the application thread.
 */

#include "../../../../../common/thread/backend/harmony/event-looper.h"
#include "../host-event-looper-probe.h"

namespace {

using namespace XOS::Common;

/** @brief Probe looper owned by the environment's thread. */
thread_local std::unique_ptr<EventLooper> looper;

/**
 * @brief Start posting tasks and timers and return a promise resolved after native dispatch.
 * @param env Environment to attach to the current thread.
 * @return Promise settled on the owner by a Common timer callback.
 */
napi_value Start(napi_env env, napi_callback_info) {
    CHECK(!looper);
    CHECK(!CreateHarmonyEventLooper(nullptr));
    auto attached = CreateHarmonyEventLooper(env, 128);
    CHECK(attached);
    looper = std::move(attached.GetValue());
    const auto duplicate = CreateHarmonyEventLooper(env);
    CHECK(!duplicate && duplicate.GetError() == std::errc::device_or_resource_busy);
    napi_deferred deferred;
    napi_value promise;
    CHECK(napi_create_promise(env, &deferred, &promise) == napi_ok);
    Tests::StartHostEventLooperProbe(*looper, [env, deferred] {
        napi_value result;
        CHECK(napi_get_boolean(env, true, &result) == napi_ok);
        CHECK(napi_resolve_deferred(env, deferred, result) == napi_ok);
    });
    return promise;
}

/**
 * @brief Destroy the looper within its environment, allowing another attachment.
 * @param env Current environment.
 * @return JavaScript undefined.
 */
napi_value Stop(napi_env env, napi_callback_info) {
    looper.reset();
    CHECK(!EventLooper::Current() && !Timer::Current());
    napi_value result;
    CHECK(napi_get_undefined(env, &result) == napi_ok);
    return result;
}

/**
 * @brief Expose the start and stop operations to the host program.
 * @param env Environment importing this module.
 * @param exports Object populated with the probe functions.
 * @return The module's exports.
 */
napi_value Register(napi_env env, napi_value exports) {
    const napi_property_descriptor methods[] = {
        {"start", nullptr, &Start, nullptr, nullptr, nullptr, napi_default, nullptr},
        {"stop", nullptr, &Stop, nullptr, nullptr, nullptr, napi_default, nullptr},
    };
    CHECK(napi_define_properties(env, exports, std::size(methods), methods) == napi_ok);
    return exports;
}

}  // namespace

#if defined(__OHOS__)
/**
 * @brief Register the probe when ArkTS imports libevent_looper_harmony_host_tests.so.
 */
__attribute__((constructor)) void RegisterHarmonyHostProbe() {
    static napi_module module{1, 0, nullptr, &Register, "event_looper_harmony_host_tests",
                              nullptr, {}};
    napi_module_register(&module);
}
#else
NAPI_MODULE(NODE_GYP_MODULE_NAME, Register)
#endif
