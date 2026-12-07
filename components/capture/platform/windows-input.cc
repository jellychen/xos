/**
 * @file windows-input.cc
 * @brief Select the first DirectShow camera or microphone independently of other device categories.
 */

#include <windows.h>
#include <dshow.h>

#include <algorithm>
#include <memory>
#include <string>

namespace XOS::Capture::Detail {

std::string DefaultWindowsInput(bool camera) {
    HRESULT initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(initialized) && initialized != RPC_E_CHANGED_MODE) {
        return {};
    }
    const auto uninitialize = [](void*) { CoUninitialize(); };
    std::unique_ptr<void, decltype(uninitialize)> apartment(SUCCEEDED(initialized) ? &initialized : nullptr, uninitialize);
    const auto release = [](auto* object) { object->Release(); };
    ICreateDevEnum* enumerator = nullptr;
    if (FAILED(CoCreateInstance(CLSID_SystemDeviceEnum, nullptr, CLSCTX_INPROC_SERVER,
            IID_ICreateDevEnum, reinterpret_cast<void**>(&enumerator)))) {
        return {};
    }
    const std::unique_ptr<ICreateDevEnum, decltype(release)> deviceEnumerator(enumerator, release);
    IEnumMoniker* entries = nullptr;
    const auto& category = camera ? CLSID_VideoInputDeviceCategory : CLSID_AudioInputDeviceCategory;
    if (enumerator->CreateClassEnumerator(category, &entries, 0) != S_OK) {
        return {};
    }
    const std::unique_ptr<IEnumMoniker, decltype(release)> ownedEntries(entries, release);
    IBindCtx* context = nullptr;
    if (FAILED(CreateBindCtx(0, &context))) {
        return {};
    }
    const std::unique_ptr<IBindCtx, decltype(release)> binding(context, release);
    IMoniker* entry = nullptr;
    while (entries->Next(1, &entry, nullptr) == S_OK) {
        const std::unique_ptr<IMoniker, decltype(release)> ownedEntry(entry, release);
        wchar_t* displayName = nullptr;
        if (FAILED(entry->GetDisplayName(context, nullptr, &displayName)) || !displayName) {
            continue;
        }
        const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> name(displayName, CoTaskMemFree);
        const int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, displayName, -1, nullptr, 0, nullptr, nullptr);
        if (size < 2) {
            continue;
        }
        std::string result(static_cast<std::size_t>(size), '\0');
        if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, displayName, -1,
                result.data(), size, nullptr, nullptr) != size) {
            continue;
        }
        // The DirectShow demuxer uses this escaped moniker as its alternative device name.
        result.pop_back();
        std::replace(result.begin(), result.end(), ':', '_');
        return result;
    }
    return {};
}

}  // namespace XOS::Capture::Detail
