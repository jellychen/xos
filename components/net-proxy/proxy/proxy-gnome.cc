/**
 * @file proxy-gnome.cc
 * @brief Updates the GNOME desktop proxy using an atomic GSettings changeset.
 */

#include "proxy-backend.h"

#include <array>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <gio/gio.h>

namespace XOS::NetProxy::Detail {
namespace {

/**
 * @brief Releases an owned GVariant, including optional values.
 */
struct VariantRelease {
    /**
     * @brief Drop a GVariant reference.
     * @param value Non-null owned value passed by unique_ptr.
     */
    void operator()(GVariant* value) const noexcept {
        g_variant_unref(value);
    }
};

/**
 * @brief Owns one settings value. Null represents an unset user key.
 */
using Variant = std::unique_ptr<GVariant, VariantRelease>;

/**
 * @brief Holds the proxy keys changed by a single operation.
 */
using Snapshot = std::array<Variant, 8>;

/**
 * @brief Owns the root settings object or one child.
 */
using Settings = std::unique_ptr<GSettings, decltype(&g_object_unref)>;

/**
 * @brief Owns a reference to a settings schema.
 */
using Schema = std::unique_ptr<GSettingsSchema, decltype(&g_settings_schema_unref)>;

/**
 * @brief Keys in the same order as the snapshots and their settings objects.
 */
constexpr std::array kKeys{
    "mode",
    "ignore-hosts",
    "host",
    "port",
    "use-authentication",
    "host",
    "port",
    "host",
};

/**
 * @brief Required GLib variant signatures in proxy snapshot order.
 */
constexpr std::array kTypes{"s", "as", "s", "i", "b", "s", "i", "s"};

/**
 * @brief Serializes comparisons and updates issued by this process.
 */
std::mutex kPreferencesMutex;

/**
 * @brief Find the standard GNOME proxy schema without invoking a fatal missing-schema path.
 * @return The borrowed schema source's schema with a new reference, or null.
 */
GSettingsSchema* FindSchema() noexcept {
    auto* source = g_settings_schema_source_get_default();
    return source == nullptr
               ? nullptr
               : g_settings_schema_source_lookup(source, "org.gnome.system.proxy", true);
}

/**
 * @brief Open the root settings in delay-apply mode.
 * @return Owned root settings or null if the schema is missing.
 */
Settings OpenSettings() noexcept {
    const Schema schema(FindSchema(), g_settings_schema_unref);
    if (!schema || g_settings_schema_get_path(schema.get()) == nullptr) {
        return {nullptr, g_object_unref};
    }
    Settings settings(g_settings_new_full(schema.get(), nullptr, nullptr), g_object_unref);

    // Children created after enabling delay-apply share the root transaction.
    g_settings_delay(settings.get());
    return settings;
}

/**
 * @brief Find a named child without issuing a fatal GLib lookup on a mismatched schema.
 * @param root Parent settings, or null if the schema is missing.
 * @param child Required child name.
 * @return Owned child settings or null when that name is unavailable.
 */
Settings GetChild(GSettings* root, const char* child) noexcept {
    if (root == nullptr) {
        return {nullptr, g_object_unref};
    }
    const std::unique_ptr<gchar*, decltype(&g_strfreev)> names(
        g_settings_list_children(root), g_strfreev);
    for (auto* name = names.get(); name != nullptr && *name != nullptr; ++name) {
        if (std::string_view(*name) == child) {
            return {g_settings_get_child(root, child), g_object_unref};
        }
    }
    return {nullptr, g_object_unref};
}

/**
 * @brief Owns a transaction and its validated GNOME settings targets.
 */
class ProxySettings final {
public:

    /**
     * @brief Open the settings schema and acquire available proxy children.
     */
    ProxySettings() noexcept
        : root_(OpenSettings()),
          http_(GetChild(root_.get(), "http")),
          https_(GetChild(root_.get(), "https")),
          socks_(GetChild(root_.get(), "socks")) {
    }

    /**
     * @brief Access the root changeset object.
     * @return Borrowed root object, or null when the schema is missing.
     */
    [[nodiscard]] GSettings* GetRoot() const noexcept {
        return root_.get();
    }

    /**
     * @brief Borrow settings objects in proxy snapshot order.
     * @return One settings object per key. Missing settings are represented by null.
     */
    [[nodiscard]] std::array<GSettings*, kKeys.size()> GetTargets() const noexcept {
        return {
            root_.get(),
            root_.get(),
            http_.get(),
            http_.get(),
            http_.get(),
            https_.get(),
            https_.get(),
            socks_.get()};
    }

    /**
     * @brief Verify the schemas provide all required proxy keys.
     * @param desired Values to validate against schema type and range, or null to check key
     * existence.
     * @return True when all keys are compatible with the supplied values.
     */
    [[nodiscard]] bool IsCompatible(const Snapshot* desired = nullptr) const noexcept {
        const auto targets = GetTargets();
        for (std::size_t index = 0; index < targets.size(); ++index) {
            if (targets[index] == nullptr) {
                return false;
            }
            GSettingsSchema* raw = nullptr;
            g_object_get(targets[index], "settings-schema", &raw, nullptr);
            const Schema schema(raw, g_settings_schema_unref);
            if (!schema || !g_settings_schema_has_key(schema.get(), kKeys[index])) {
                return false;
            }
            const std::unique_ptr<GSettingsSchemaKey, decltype(&g_settings_schema_key_unref)> key(
                g_settings_schema_get_key(schema.get(), kKeys[index]), g_settings_schema_key_unref);
            const auto* type = G_VARIANT_TYPE(kTypes[index]);
            if (!g_variant_type_equal(g_settings_schema_key_get_value_type(key.get()), type)) {
                return false;
            }
            if (desired != nullptr && (*desired)[index]) {
                GVariant* value = (*desired)[index].get();
                if (!g_variant_is_of_type(value, type) ||
                    !g_settings_schema_key_range_check(key.get(), value)) {
                    return false;
                }
            }
        }
        return true;
    }

private:

    /**
     * @brief Root delayed transaction and its three protocol-specific children.
     */
    Settings root_;
    Settings http_;
    Settings https_;
    Settings socks_;
};

/**
 * @brief Read explicit user values so absence can be restored with reset.
 * @param targets Settings object for each key in snapshot order.
 * @return Snapshot owning the saved user values.
 */
Snapshot Read(const std::array<GSettings*, kKeys.size()>& targets) noexcept {
    Snapshot current;
    for (std::size_t index = 0; index < current.size(); ++index) {
        current[index].reset(g_settings_get_user_value(targets[index], kKeys[index]));
    }
    return current;
}

/**
 * @brief Compare user values, treating absence as a distinct state.
 * @param left Current settings.
 * @param right Expected snapshot.
 * @return True if all changed keys still match.
 */
bool Matches(const Snapshot& left, const Snapshot& right) noexcept {
    for (std::size_t index = 0; index < left.size(); ++index) {
        if (static_cast<bool>(left[index]) != static_cast<bool>(right[index]) ||
            (left[index] && !g_variant_equal(left[index].get(), right[index].get()))) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Stage and atomically apply one set of proxy keys.
 * @param settings Root delayed preferences.
 * @param targets Settings object for each key.
 * @param values Requested user values, including resets.
 * @return Success, permission failure, or failed readback.
 */
std::error_code Save(
    GSettings*                                  settings,
    const std::array<GSettings*, kKeys.size()>& targets,
    const Snapshot&                             values) noexcept {
    for (std::size_t index = 0; index < values.size(); ++index) {
        if (!g_settings_is_writable(targets[index], kKeys[index])) {
            g_settings_revert(settings);
            return std::make_error_code(std::errc::permission_denied);
        }
        if (!values[index]) {
            g_settings_reset(targets[index], kKeys[index]);
        } else if (!g_settings_set_value(targets[index], kKeys[index], values[index].get())) {
            g_settings_revert(settings);
            return std::make_error_code(std::errc::io_error);
        }
    }
    g_settings_apply(settings);
    g_settings_sync();
    return Matches(Read(targets), values) ? std::error_code{}
                                          : std::make_error_code(std::errc::io_error);
}

/**
 * @brief Construct a snapshot containing the requested manual proxy.
 * @param options Validated endpoint and exclusions.
 * @return Owned values staged as one changeset.
 * @throws std::bad_alloc If storage for bypass strings cannot be allocated.
 */
Snapshot MakeSnapshot(const ProxyOptions& options) {
    std::vector<const char*> bypass;
    bypass.reserve(options.bypass_.size());
    for (const auto& entry : options.bypass_) {
        bypass.push_back(entry.c_str());
    }
    // GNOME's GIO resolver interpolates the stored host directly into an HTTP URI.
    const auto host =
        options.host_.find(':') == std::string::npos ? options.host_ : "[" + options.host_ + "]";
    return {
        Variant(g_variant_ref_sink(g_variant_new_string("manual"))),
        Variant(g_variant_ref_sink(g_variant_new_strv(bypass.data(), bypass.size()))),
        Variant(g_variant_ref_sink(g_variant_new_string(host.c_str()))),
        Variant(g_variant_ref_sink(g_variant_new_int32(options.port_))),
        Variant(g_variant_ref_sink(g_variant_new_boolean(false))),
        Variant(g_variant_ref_sink(g_variant_new_string(host.c_str()))),
        Variant(g_variant_ref_sink(g_variant_new_int32(options.port_))),
        Variant(g_variant_ref_sink(g_variant_new_string(""))),
    };
}

}  // namespace

/**
 * @brief Check whether GNOME proxy preferences are present.
 * @return True if the standard schema is installed.
 */
bool SupportsProxy() noexcept {
    return ProxySettings().IsCompatible();
}

/**
 * @brief Apply a manual proxy with its exact previous user values retained.
 * @param options Validated endpoint and exclusions.
 * @return Restoration callback or a settings error.
 * @throws std::bad_alloc If storage for snapshots cannot be allocated.
 */
Result<RestoreProxy> ApplyProxy(const ProxyOptions& options) {
    if (options.host_.find(':') != std::string::npos &&
        !g_hostname_is_ip_address(options.host_.c_str())) {
        return Result<RestoreProxy>::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    const std::lock_guard lock(kPreferencesMutex);
    const ProxySettings   settings;
    const auto            applied = std::make_shared<Snapshot>(MakeSnapshot(options));
    if (!settings.IsCompatible(applied.get())) {
        return Result<RestoreProxy>::Failure(
            std::make_error_code(std::errc::operation_not_supported));
    }
    const auto   targets  = settings.GetTargets();
    const auto   previous = std::make_shared<Snapshot>(Read(targets));
    RestoreProxy restore  = [previous, applied]() {
        const std::lock_guard restoreLock(kPreferencesMutex);
        const ProxySettings   settings;
        if (!settings.IsCompatible(previous.get())) {
            return std::make_error_code(std::errc::operation_not_supported);
        }
        const auto targets = settings.GetTargets();
        if (!Matches(Read(targets), *applied)) {
            return std::make_error_code(std::errc::state_not_recoverable);
        }
        return Save(settings.GetRoot(), targets, *previous);
    };

    // All resources needed to restore the previous state exist before writing.
    if (const auto error = Save(settings.GetRoot(), targets, *applied); error) {
        return Result<RestoreProxy>::Failure(error);
    }
    return Result<RestoreProxy>::Success(std::move(restore));
}

}  // namespace XOS::NetProxy::Detail
