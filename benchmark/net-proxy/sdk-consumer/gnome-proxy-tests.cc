/**
 * @file gnome-proxy-tests.cc
 * @brief Verifies GNOME proxy changes against a private GSettings memory backend.
 */

#include <net-proxy/net-proxy.h>

#include <cstdlib>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>

#include <gio/gio.h>

namespace {

using XOS::NetProxy::SystemProxy;

/**
 * @brief Fail the test with a short diagnostic.
 * @param condition Expected condition.
 * @param message Test invariant for failure output.
 */
void Require(bool condition, std::string_view message) {
    if (!condition) {
        std::cerr << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

/**
 * @brief Read and compare a settings string with the supplied value.
 * @param settings Independent settings object for observing native changes.
 * @param key String setting to compare.
 * @param expected Exact expected content.
 * @return True when the content matches.
 */
bool Equals(GSettings* settings, const char* key, std::string_view expected) {
    const std::unique_ptr<char, decltype(&g_free)> value(
        g_settings_get_string(settings, key), g_free);
    return value && expected == value.get();
}

/**
 * @brief Check that a GNOME consumer can use the stored host and port in an HTTP URI.
 * @param settings Native HTTP or HTTPS settings object.
 * @return True if the endpoint encodes the requested IPv6 literal and port.
 */
bool IsUsableIpv6Endpoint(GSettings* settings) {
    const std::unique_ptr<char, decltype(&g_free)> host(
        g_settings_get_string(settings, "host"), g_free);
    const auto port = g_settings_get_int(settings, "port");
    const auto uri  = std::string("http://") + host.get() + ":" + std::to_string(port);
    const std::unique_ptr<GSocketConnectable, decltype(&g_object_unref)> endpoint(
        g_network_address_parse_uri(uri.c_str(), 0, nullptr), g_object_unref);
    return port == 18080 && std::string_view(host.get()) == "[2001:db8::42]" && endpoint &&
           g_network_address_get_port(G_NETWORK_ADDRESS(endpoint.get())) == 18080;
}

/**
 * @brief Round-trip a manual proxy and preserve an independent change on conflict.
 */
void VerifyRestore() {
    using Settings = std::unique_ptr<GSettings, decltype(&g_object_unref)>;
    const Settings root(g_settings_new("org.gnome.system.proxy"), g_object_unref);
    const Settings http(g_settings_get_child(root.get(), "http"), g_object_unref);
    const Settings https(g_settings_get_child(root.get(), "https"), g_object_unref);
    const Settings socks(g_settings_get_child(root.get(), "socks"), g_object_unref);

    // Explicit values and untouched defaults must both survive the transaction.
    Require(g_settings_set_string(root.get(), "mode", "auto"), "could not seed proxy mode");
    Require(g_settings_set_string(http.get(), "host", "original.test"), "could not seed HTTP host");
    Require(g_settings_set_boolean(http.get(), "use-authentication", true), "could not seed auth");
    Require(g_settings_set_string(socks.get(), "host", "socks.test"), "could not seed SOCKS host");

    auto active =
        SystemProxy::Apply({.host_ = "2001:db8::42", .port_ = 18080, .bypass_ = {"localhost"}});
    Require(static_cast<bool>(active), "IPv6 proxy application failed");
    Require(Equals(root.get(), "mode", "manual"), "manual proxy mode was not applied");
    Require(
        IsUsableIpv6Endpoint(http.get()) && IsUsableIpv6Endpoint(https.get()),
        "GNOME proxy endpoint does not produce a valid IPv6 HTTP URI");
    Require(
        !g_settings_get_boolean(http.get(), "use-authentication") &&
            Equals(socks.get(), "host", ""),
        "manual scope kept unrelated authentication or SOCKS routing");
    const auto busy = SystemProxy::Apply("127.0.0.1", 18081);
    Require(
        !busy && busy.GetError() == std::errc::device_or_resource_busy,
        "the process held multiple settings transactions");

    Require(static_cast<bool>(active.GetValue().Restore()), "restore did not succeed");
    Require(static_cast<bool>(active.GetValue().Restore()), "restore was not idempotent");
    const std::unique_ptr<GVariant, decltype(&g_variant_unref)> httpsHost(
        g_settings_get_user_value(https.get(), "host"), g_variant_unref);
    Require(
        Equals(root.get(), "mode", "auto") && Equals(http.get(), "host", "original.test") &&
            g_settings_get_boolean(http.get(), "use-authentication") &&
            Equals(socks.get(), "host", "socks.test") && !httpsHost,
        "restore did not preserve the original settings and absent user values");

    auto replaced = SystemProxy::Apply("127.0.0.1", 18081);
    Require(static_cast<bool>(replaced), "second proxy application failed");
    Require(
        g_settings_set_string(http.get(), "host", "external.test"), "could not simulate an edit");
    const auto conflict = replaced.GetValue().Restore();
    Require(
        !conflict && conflict.GetError() == std::errc::state_not_recoverable &&
            Equals(http.get(), "host", "external.test"),
        "restore overwrote an external edit or hid the conflict");
    auto reacquired = SystemProxy::Apply("127.0.0.1", 18082);
    Require(static_cast<bool>(reacquired), "conflict left the process guard held");
    Require(static_cast<bool>(reacquired.GetValue().Restore()), "could not restore after conflict");
    Require(
        Equals(http.get(), "host", "external.test"), "later restore discarded the external edit");
}

}  // namespace

/**
 * @brief Verify GSettings behavior without accessing the desktop's proxy store.
 * @param count Number of command-line arguments.
 * @param arguments Schema directory and expected compatibility mode.
 * @return Zero when the selected fixture passes.
 */
int main(int count, char** arguments) {
    Require(count == 3, "expected a schema directory and compatibility mode");
    Require(
        g_setenv("GSETTINGS_BACKEND", "memory", TRUE) &&
            g_setenv("GSETTINGS_SCHEMA_DIR", arguments[1], TRUE),
        "could not select an isolated in-memory settings fixture");
    if (std::string_view(arguments[2]) == "incompatible") {
        Require(!SystemProxy::IsSupported(), "a mismatched schema was reported as supported");
        const auto status = SystemProxy::Apply("127.0.0.1", 18080);
        Require(
            !status && status.GetError() == std::errc::operation_not_supported,
            "a mismatched schema did not return a recoverable error");
        const auto retry = SystemProxy::Apply("127.0.0.1", 18080);
        Require(
            !retry && retry.GetError() == std::errc::operation_not_supported,
            "schema failure left the process guard held");
    } else {
        Require(SystemProxy::IsSupported(), "could not open the compatible test schema");
        VerifyRestore();
    }
}
