/**
 * @file system-preferences.cc
 * @brief Reads the device configuration shared by Android and Wear OS applications.
 */

#include "../system-preferences.h"
#include "../detail/result.h"
#include "../../system.h"

#include "common/functional/scope-exit.h"

#include <atomic>

#include <android/api-level.h>
#include <android/configuration.h>

namespace XOS::OS {
namespace {

/**
 * @brief Process VM registered by the embedding application.
 */
std::atomic<JavaVM*> javaVM{nullptr};

/**
 * @brief Read one setting in a bounded JNI frame on the calling thread.
 * @tparam T Owned preference type.
 * @tparam Reader Reads the borrowed Configuration without retaining JNI references.
 * @param read Native decoder for the desired setting.
 * @return The decoded value or the error that prevented the query.
 */
template <class T, class Reader>
Result<T> WithConfiguration(Reader read) {
    auto* vm = javaVM.load();
    if (!vm) {
        return Detail::Unsupported<T>();
    }
    JNIEnv*    env    = nullptr;
    const auto status = vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6);
    if (status == JNI_EDETACHED) {
        if (vm->AttachCurrentThreadAsDaemon(&env, nullptr) != JNI_OK) {
            return Result<T>::Failure(
                std::make_error_code(std::errc::resource_unavailable_try_again));
        }
    } else if (status != JNI_OK || env->ExceptionCheck()) {
        /* Preserve any exception that was already pending in the caller. */
        return Result<T>::Failure(std::make_error_code(std::errc::operation_canceled));
    }
    const Common::ScopeExit detach([&]() noexcept {
        if (status == JNI_EDETACHED) {
            vm->DetachCurrentThread();
        }
    });
    if (env->PushLocalFrame(16) < 0) {
        env->ExceptionClear();
        return Result<T>::Failure(std::make_error_code(std::errc::not_enough_memory));
    }
    const Common::ScopeExit cleanup([&]() noexcept {
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
        env->PopLocalFrame(nullptr);
    });

    const auto resources = env->FindClass("android/content/res/Resources");
    if (!resources) {
        return Detail::Unsupported<T>();
    }
    const auto getSystem =
        env->GetStaticMethodID(resources, "getSystem", "()Landroid/content/res/Resources;");
    if (!getSystem) {
        return Detail::Unsupported<T>();
    }
    const auto system = env->CallStaticObjectMethod(resources, getSystem);
    if (env->ExceptionCheck() || !system) {
        return Detail::Unsupported<T>();
    }
    const auto getConfiguration =
        env->GetMethodID(resources, "getConfiguration", "()Landroid/content/res/Configuration;");
    if (!getConfiguration) {
        return Detail::Unsupported<T>();
    }
    const auto configuration = env->CallObjectMethod(system, getConfiguration);
    if (env->ExceptionCheck() || !configuration) {
        return Detail::Unsupported<T>();
    }
    const auto type = env->GetObjectClass(configuration);
    return type ? read(env, configuration, type) : Detail::Unsupported<T>();
}

/**
 * @brief Read the complete uiMode bit field, including the device type and night mode.
 * @return Android Configuration.uiMode or an error.
 */
Result<jint> ReadUiMode() {
    return WithConfiguration<jint>([](JNIEnv* env, jobject configuration, jclass type) {
        const auto field = env->GetFieldID(type, "uiMode", "I");
        if (!field) {
            return Detail::Unsupported<jint>();
        }
        const auto mode = env->GetIntField(configuration, field);
        return env->ExceptionCheck() ? Detail::Unsupported<jint>() : Result<jint>::Success(mode);
    });
}

/**
 * @brief Select the first locale on both sides of the Android 7 locale list change.
 * @param env Current thread's JNI environment.
 * @param configuration Borrowed system configuration.
 * @param type Class of the configuration.
 * @return Local reference to the primary locale, or null on failure.
 */
jobject PrimaryLocale(JNIEnv* env, jobject configuration, jclass type) {
    if (android_get_device_api_level() < 24) {
        const auto field = env->GetFieldID(type, "locale", "Ljava/util/Locale;");
        return field ? env->GetObjectField(configuration, field) : nullptr;
    }
    const auto getLocales = env->GetMethodID(type, "getLocales", "()Landroid/os/LocaleList;");
    if (!getLocales) {
        return nullptr;
    }
    const auto locales = env->CallObjectMethod(configuration, getLocales);
    if (env->ExceptionCheck() || !locales) {
        return nullptr;
    }
    const auto list = env->GetObjectClass(locales);
    const auto get  = list ? env->GetMethodID(list, "get", "(I)Ljava/util/Locale;") : nullptr;
    return get ? env->CallObjectMethod(locales, get, 0) : nullptr;
}

}  // namespace

/**
 * @brief Share only the process VM with native preference readers.
 * @param vm Android runtime, or null to disable JNI queries.
 */
void SetAndroidJavaVM(JavaVM* vm) noexcept {
    javaVM.store(vm);
}

namespace Detail {

/**
 * @brief Detect the watch form factor even in a universal Android binary.
 * @return True for a dedicated watch build or an Android watch configuration.
 */
bool IsAndroidWatch() {
    if (GetBackend() == "wearos") {
        return true;
    }
    constexpr jint kTypeMask = 0x0f;
    const auto     mode      = ReadUiMode();
    return mode && (mode.GetValue() & kTypeMask) == ACONFIGURATION_UI_MODE_TYPE_WATCH;
}

/**
 * @brief Preserve the script, region and extensions of the primary language.
 * @return Owned BCP 47 language tag or a query error.
 */
Result<std::string> ReadAndroidLanguage() {
    return WithConfiguration<std::string>([](JNIEnv* env, jobject configuration, jclass type) {
        const auto locale = PrimaryLocale(env, configuration, type);
        if (env->ExceptionCheck() || !locale) {
            return Unsupported<std::string>();
        }
        const auto cls = env->GetObjectClass(locale);
        const auto tag =
            cls ? env->GetMethodID(cls, "toLanguageTag", "()Ljava/lang/String;") : nullptr;
        if (!tag) {
            return Unsupported<std::string>();
        }
        const auto value = static_cast<jstring>(env->CallObjectMethod(locale, tag));
        if (env->ExceptionCheck() || !value) {
            return Unsupported<std::string>();
        }
        const auto* chars = env->GetStringUTFChars(value, nullptr);
        if (!chars) {
            return Result<std::string>::Failure(std::make_error_code(std::errc::not_enough_memory));
        }
        const Common::ScopeExit release(
            [&]() noexcept { env->ReleaseStringUTFChars(value, chars); });
        return *chars ? Result<std::string>::Success(chars) : Unsupported<std::string>();
    });
}

/**
 * @brief Decode the night mode bits without guessing a value for an undefined mode.
 * @return Light, dark, or a query error.
 */
Result<SystemTheme> ReadAndroidTheme() {
    const auto mode = ReadUiMode();
    if (!mode) {
        return Result<SystemTheme>::Failure(mode.GetError());
    }
    constexpr jint kNightMask = 0x30;
    switch ((mode.GetValue() & kNightMask) >> 4) {
    case ACONFIGURATION_UI_MODE_NIGHT_NO:  return Result<SystemTheme>::Success(SystemTheme::LIGHT);
    case ACONFIGURATION_UI_MODE_NIGHT_YES: return Result<SystemTheme>::Success(SystemTheme::DARK);
    default:                               return Unsupported<SystemTheme>();
    }
}

}  // namespace Detail
}  // namespace XOS::OS
