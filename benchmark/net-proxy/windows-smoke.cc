/**
 * @file windows-smoke.cc
 * @brief Runs native Windows Wintun and isolated WinINet restoration acceptance.
 */

#include "udp-probe.h"

#include <common/functional/scope-exit.h>

#include <array>
#include <chrono>
#include <iostream>
#include <string>
#include <string_view>

#include <windows.h>
#include <wininet.h>

namespace {

using namespace XOS::NetProxy;

/**
 * @brief Effective WinINet settings changed by the proxy backend.
 */
struct ProxySnapshot {
    /**
     * @brief Native connection and auto-configuration flags.
     */
    DWORD flags_ = 0;

    /**
     * @brief Manual server list, bypass list and automatic configuration URL.
     */
    std::array<std::wstring, 3> values_;

    /**
     * @brief Check for an exact restoration of the managed values.
     * @param other Profile recorded before the test.
     * @return True if all connection settings match.
     */
    bool operator==(const ProxySnapshot& other) const = default;
};

/**
 * @brief Read the current profile independently of the component under test.
 * @return Snapshot or native WinINet error.
 */
Result<ProxySnapshot> ReadSnapshot() {
    std::array<INTERNET_PER_CONN_OPTIONW, 4> values{};
    values[0].dwOption = INTERNET_PER_CONN_FLAGS;
    values[1].dwOption = INTERNET_PER_CONN_PROXY_SERVER;
    values[2].dwOption = INTERNET_PER_CONN_PROXY_BYPASS;
    values[3].dwOption = INTERNET_PER_CONN_AUTOCONFIG_URL;
    INTERNET_PER_CONN_OPTION_LISTW query{};
    query.dwSize                        = sizeof(query);
    query.dwOptionCount                 = static_cast<DWORD>(values.size());
    query.pOptions                      = values.data();
    DWORD                        length = sizeof(query);
    const XOS::Common::ScopeExit freeValues([&values]() noexcept {
        for (std::size_t index = 1; index < values.size(); ++index) {
            if (values[index].Value.pszValue != nullptr) {
                static_cast<void>(GlobalFree(values[index].Value.pszValue));
            }
        }
    });
    if (!InternetQueryOptionW(nullptr, INTERNET_OPTION_PER_CONNECTION_OPTION, &query, &length)) {
        return Result<ProxySnapshot>::Failure(
            std::error_code(static_cast<int>(GetLastError()), std::system_category()));
    }
    ProxySnapshot snapshot;
    snapshot.flags_ = values[0].Value.dwValue;
    for (std::size_t index = 0; index < snapshot.values_.size(); ++index) {
        if (const auto* value = values[index + 1].Value.pszValue; value != nullptr) {
            snapshot.values_[index] = value;
        }
    }
    return Result<ProxySnapshot>::Success(std::move(snapshot));
}

/**
 * @brief Write an observed profile independently of the component under test.
 * @param snapshot Test profile whose strings are kept alive for the native call.
 * @return Success or the WinINet write error.
 */
std::error_code WriteSnapshot(const ProxySnapshot& snapshot) noexcept {
    std::array<INTERNET_PER_CONN_OPTIONW, 4> values{};
    values[0].dwOption      = INTERNET_PER_CONN_FLAGS;
    values[0].Value.dwValue = snapshot.flags_;
    values[1].dwOption      = INTERNET_PER_CONN_PROXY_SERVER;
    values[2].dwOption      = INTERNET_PER_CONN_PROXY_BYPASS;
    values[3].dwOption      = INTERNET_PER_CONN_AUTOCONFIG_URL;
    for (std::size_t index = 0; index < snapshot.values_.size(); ++index) {
        values[index + 1].Value.pszValue = const_cast<wchar_t*>(snapshot.values_[index].c_str());
    }
    INTERNET_PER_CONN_OPTION_LISTW options{};
    options.dwSize        = sizeof(options);
    options.dwOptionCount = static_cast<DWORD>(values.size());
    options.pOptions      = values.data();
    if (!InternetSetOptionW(
            nullptr, INTERNET_OPTION_PER_CONNECTION_OPTION, &options, sizeof(options))) {
        return {static_cast<int>(GetLastError()), std::system_category()};
    }
    static_cast<void>(InternetSetOptionW(nullptr, INTERNET_OPTION_REFRESH, nullptr, 0));
    return {};
}

/**
 * @brief Verify that restoration leaves a profile changed by another writer intact.
 * @param original Profile to restore when the smoke test ends.
 * @return Success after observing the conflict and restoring the original test environment.
 */
Result<void> CheckProxyConflict(const ProxySnapshot& original) {
    XOS::Common::ScopeExit reset(
        [&original]() noexcept { static_cast<void>(WriteSnapshot(original)); });
    auto owner = SystemProxy::Apply("127.0.0.1", 18081);
    if (!owner) {
        return Result<void>::Failure(owner.GetError());
    }
    auto edited = ReadSnapshot();
    if (!edited) {
        return Result<void>::Failure(edited.GetError());
    }
    edited.GetValue().values_[1] = L"external.test";
    if (const auto error = WriteSnapshot(edited.GetValue()); error) {
        return Result<void>::Failure(error);
    }
    const auto conflict = owner.GetValue().Restore();
    const auto after    = ReadSnapshot();
    if (!after) {
        return Result<void>::Failure(after.GetError());
    }
    if (conflict || conflict.GetError() != std::errc::state_not_recoverable ||
        after.GetValue() != edited.GetValue()) {
        return Result<void>::Failure(std::make_error_code(std::errc::protocol_error));
    }
    if (const auto error = WriteSnapshot(original); error) {
        return Result<void>::Failure(error);
    }
    const auto restored = ReadSnapshot();
    if (!restored) {
        return Result<void>::Failure(restored.GetError());
    }
    if (restored.GetValue() != original) {
        return Result<void>::Failure(std::make_error_code(std::errc::protocol_error));
    }
    reset.Release();
    return Result<void>::Success();
}

/**
 * @brief Verify that a proxy change is applied and its settings are restored.
 * @return Success only after exact WinINet readback confirms restoration.
 */
Result<void> CheckProxy() {
    const auto before = ReadSnapshot();
    if (!before) {
        return Result<void>::Failure(before.GetError());
    }
    auto proxy =
        SystemProxy::Apply({.host_ = "127.0.0.1", .port_ = 18080, .bypass_ = {"localhost"}});
    if (!proxy) {
        return Result<void>::Failure(proxy.GetError());
    }

    const auto changed  = ReadSnapshot();
    const auto restored = proxy.GetValue().Restore();
    if (!restored) {
        return restored;
    }
    const auto after = ReadSnapshot();
    if (!changed || !after) {
        return Result<void>::Failure(!changed ? changed.GetError() : after.GetError());
    }
    const bool changedCorrectly =
        (changed.GetValue().flags_ & PROXY_TYPE_PROXY) != 0 &&
        changed.GetValue().values_[0].find(L"127.0.0.1:18080") != std::wstring::npos;
    if (!changedCorrectly || after.GetValue() != before.GetValue()) {
        return Result<void>::Failure(std::make_error_code(std::errc::protocol_error));
    }
    return CheckProxyConflict(before.GetValue());
}

/**
 * @brief Create an actual adapter from a signed Wintun DLL and run the UDP fixture.
 * @param dll Absolute path to the host-architecture Wintun DLL.
 * @return Success after verified packet exchange and accounting, or a native error.
 */
Result<void> CheckWintun(const std::filesystem::path& dll) {
    const NetworkOptions options{
        .name_        = "XOS VPN test " + std::to_string(GetCurrentProcessId()),
        .mtu_         = 1500,
        .address_     = std::string(Benchmark::kLocalAddress) + "/30",
        .driver_path_ = dll,
    };
    auto network = AsyncVirtualNetwork::Open(options);
    if (!network) {
        return Result<void>::Failure(network.GetError());
    }
    return Benchmark::RunUdpProbe(
        network.GetValue(), XOS::Common::Deadline::After(std::chrono::seconds(7)));
}

/**
 * @brief Print a test result including the native error category and code on failure.
 * @param name Label of the selected smoke test.
 * @param result Check result to report.
 * @return Zero on success or one on failure.
 */
int Report(std::string_view name, const Result<void>& result) {
    if (!result) {
        const auto error = result.GetError();
        std::cerr << name << ": " << error.category().name() << ':' << error.value() << ' '
                  << error.message() << '\n';
        return 1;
    }
    std::cout << name << " passed\n";
    return 0;
}

}  // namespace

/**
 * @brief Execute an explicitly requested native Windows acceptance check.
 * @param argc Number of command-line arguments.
 * @param argv Wide arguments to preserve DLL paths containing Unicode.
 * @return Zero on success, one on failure, or two for invalid arguments.
 */
int wmain(int argc, wchar_t** argv) {
    if (argc == 2 && std::wstring_view(argv[1]) == L"--proxy") {
        return Report("WinINet application and exact restoration", CheckProxy());
    }
    if (argc == 3 && std::wstring_view(argv[1]) == L"--wintun") {
        return Report("Wintun UDP packet round trip and statistics", CheckWintun(argv[2]));
    }
    std::cerr << "Use --proxy or --wintun <absolute-dll-path> in a disposable Windows session\n";
    return 2;
}
