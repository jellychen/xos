option("nxr_platform_linux_x11_tests")
    set_default(false)
    set_showmenu(true)
    set_description("Run the clipboard integration test with a private Xvfb display")
option_end()

option("nxr_platform_linux_input_tests")
    set_default(false)
    set_showmenu(true)
    set_description("Run global input integration tests with a private Xvfb display and XTEST")
option_end()

if is_plat("macosx", "windows", "mingw", "linux", "iphoneos", "watchos", "appletvos", "applexros", "android", "harmony") then
    target("platform_status_recovery_tests")
        set_kind("binary")
        set_languages("cxx20")
        set_default(false)
        add_deps("common")
        add_files("../tests/platform-status-recovery-tests.cc", "../tests/platform-status-accuracy.cc",
            "../../components/platform/backend/backend.cc", "../../components/platform/backend/desktop-internal.cc",
            "../../components/platform/backend/status.cc", "../../components/platform/backend/status-signals.cc", "../../components/platform/backend/status/status-subscription.cc",
            "../../components/platform/backend/schedule.cc", "../../components/platform/backend/apple-notification-queue.cc")
        if is_plat("android") then
            set_runtimes("c++_shared")
        end
        if is_plat("macosx", "windows", "mingw", "linux") then
            add_tests("native_recovery", {group = "platform-release", timeout = 45})
            add_tests("retired_callbacks", {group = "platform-release", timeout = 15, runargs = {"--retired-callbacks"}})
            add_tests("cross_cancel", {group = "platform-release", timeout = 15, runargs = {"--cross-cancel"}})
            add_tests("schedule_reentry", {group = "platform-release", timeout = 15, runargs = {"--schedule-reentry"}})
            add_tests("schedule_errors", {group = "platform-release", timeout = 15, runargs = {"--schedule-errors"}})
            add_tests("reminder_reentry", {group = "platform-release", timeout = 15, runargs = {"--reminder-reentry"}})
            add_tests("subscription_reentry", {group = "platform-release", timeout = 15, runargs = {"--subscription-reentry"}})
            add_tests("read_recovery", {group = "platform-release", timeout = 15, runargs = {"--read-recovery"}})
            add_tests("resource_recovery", {group = "platform-release", timeout = 15, runargs = {"--resource-recovery"}})
            add_tests("clock_extremes", {group = "platform-release", timeout = 15, runargs = {"--clock-extremes"}})
            add_tests("cancel_drain", {group = "platform-release", timeout = 20, runargs = {"--cancel-drain"}})
            add_tests("cancel_registration", {group = "platform-release", timeout = 15, runargs = {"--cancel-registration"}})
            add_tests("sampled_registration_recovery", {group = "platform-release", timeout = 15, runargs = {"--sampled-registration-recovery"}})
            add_tests("unsupported", {group = "platform-release", timeout = 15, runargs = {"--unsupported"}})
            add_tests("peripherals", {group = "platform-release", timeout = 30, runargs = {"--peripherals"}})
            add_tests("network_interfaces", {group = "platform-release", timeout = 15, runargs = {"--network-interfaces"}})
            add_tests("status_accuracy", {group = "platform-release", timeout = 20, runargs = {"--status-accuracy"}})
        end
    target_end()
end

if is_plat("macosx") then
    target("platform_macos_input_method_tests")
        set_kind("binary")
        set_languages("cxx20")
        set_default(false)
        add_deps("platform_backend")
        add_mxflags("-fobjc-arc")
        add_files("../tests/platform-input-method-macos-tests.mm")
        add_tests("snapshot", {group = "platform-release", timeout = 15})
        add_tests("switch", {group = "platform-input-method-native", timeout = 20,
            runargs = {"--switch"}})
        add_tests("background_shortcut", {group = "platform-release", timeout = 12,
            runargs = {"--background-shortcut"}})
    target_end()
end

if is_plat("iphoneos", "watchos", "appletvos", "applexros") then
    target("platform_apple_target_tests")
        set_kind("binary")
        set_languages("cxx20")
        set_default(false)
        add_deps("platform_backend")
        add_files("../tests/platform-apple-target-tests.cc")
    target_end()
end

if is_plat("macosx", "windows", "mingw", "linux") then
    target("platform_status_relay_tests")
        set_kind("binary")
        set_languages("cxx20")
        set_default(false)
        add_files("../tests/platform-status-relay-tests.cc", "../../components/platform/backend/status-signals.cc")
        if is_plat("linux") then
            add_syslinks("pthread")
        end
        add_tests("status_relay", {group = "platform-release", timeout = 20})
    target_end()

    target("platform_desktop_shortcut_tests")
        set_kind("binary")
        set_languages("cxx20")
        set_default(false)
        add_deps("platform_backend")
        add_files("../tests/platform-desktop-shortcut-tests.cc")
        if is_plat("macosx") then
            add_frameworks("CoreFoundation")
        end
        add_tests("desktop_shortcut", {group = "platform-release", timeout = 20})
    target_end()

    target("platform_tests")
        set_kind("binary")
        set_languages("cxx20")
        set_default(false)
        add_deps("platform_backend")
        add_files("../tests/platform_tests.cc")
        if is_plat("macosx") then
            add_files("../tests/platform_apple_notifications.mm")
        end
        add_tests("platform", {group = "platform-release", timeout = 90})
        add_tests("file_open", {group = "platform-release", timeout = 15, runargs = {"--file-open"}})
        if is_plat("linux") then
            add_tests("file_open_handler", {group = "platform-release", timeout = 15, runargs = {"--file-open-handler"}})
        end
        if is_plat("windows", "mingw") then
            add_tests("login_startup", {group = "platform-release", timeout = 15, runargs = {"--login-startup"}})
            add_tests("file_open_mta", {group = "platform-release", timeout = 15, runargs = {"--file-open-mta"}})
        end
        add_tests("environment", {group = "platform-release", timeout = 15, runargs = {"--environment"}})
        add_tests("global_input", {group = "platform-release", timeout = 15, runargs = {"--global-input"}})
        add_tests("resources", {group = "platform-release", timeout = 15, runargs = {"--resources"}})
        add_tests("directories", {group = "platform-release", timeout = 15, runargs = {"--directories"}})
    target_end()

    target("platform_file_watch_tests")
        set_kind("binary")
        set_languages("cxx20")
        set_default(false)
        add_deps("platform_backend")
        add_files("../tests/platform-file-watch-tests.cc")
        if is_plat("linux") then
            add_defines("NXR_PLATFORM_HAS_FILE_WATCH")
        end
        add_tests("file_changes", {group = "platform-release", timeout = 60})
        add_tests("resource_churn", {group = "platform-release", timeout = 30, runargs = {"--stress"}})
        add_tests("native_notifications", {group = "platform-release", timeout = 60, runargs = {"--native"}})
    target_end()

    target("platform_file_watch_recovery_tests")
        set_kind("binary")
        set_languages("cxx20")
        set_default(false)
        add_deps("common")
        add_defines("NXR_PLATFORM_HAS_FILE_WATCH")
        add_files("../tests/platform-file-watch-recovery-tests.cc", "../../components/platform/backend/backend.cc",
            "../../components/platform/backend/desktop-internal.cc", "../../components/platform/backend/files/file-snapshot.cc", "../../components/platform/backend/files/file-watch-subscription.cc")
        if is_plat("windows", "mingw") then
            add_files("../../components/platform/backend/impls/windows/file-metadata.cc")
        else
            add_files("../../components/platform/backend/impls/generic/posix-file-metadata.cc")
        end
        add_tests("retired_callbacks", {group = "platform-release", timeout = 20})
        add_tests("setup_recovery", {group = "platform-release", timeout = 20, runargs = {"--setup-recovery"}})
        add_tests("cancel_drain", {group = "platform-release", timeout = 20, runargs = {"--cancel-drain"}})
    target_end()
end

if is_plat("linux") then
    target("platform_linux_file_open_portal_tests")
        set_kind("binary")
        set_languages("cxx20")
        set_default(false)
        add_deps("platform_backend")
        add_rules("nxr.platform.linux-file-open")
        add_files("../tests/platform-linux-file-open-portal-tests.cc")
        add_tests("private_portal", {group = "platform-release", timeout = 20})
    target_end()

    target("platform_linux_system_benchmark")
        set_kind("binary")
        set_languages("cxx20")
        set_default(false)
        add_deps("platform_backend")
        add_files("linux-system-benchmark.cc")
    target_end()

    target("platform_linux_bluetooth_tests")
        set_kind("binary")
        set_languages("cxx20")
        set_default(false)
        add_deps("platform_backend")
        add_files("../tests/platform-linux-bluetooth-tests.cc")
        add_tests("bluetooth", {group = "platform-release", timeout = 20})
    target_end()

    target("platform_linux_input_method_tests")
        set_kind("binary")
        set_languages("cxx20")
        set_default(false)
        add_deps("platform_backend")
        add_files("../tests/platform-linux-input-method-tests.cc")
        add_tests("input_method", {group = "platform-release", timeout = 15})
    target_end()

    target("platform_linux_power_tests")
        set_kind("binary")
        set_languages("cxx20")
        set_default(false)
        add_deps("platform_backend")
        add_files("../tests/platform-linux-power-tests.cc")
        add_tests("power_status", {group = "platform-release", timeout = 30})
    target_end()

    target("platform_linux_command_tests")
        set_kind("binary")
        set_languages("cxx20")
        set_default(false)
        add_deps("platform_backend")
        add_files("../tests/platform-linux-command-tests.cc")
        add_tests("command_output", {group = "platform-release", timeout = 60})
    target_end()

    target("platform_linux_clipboard_tests")
        set_kind("binary")
        set_languages("cxx20")
        set_default(false)
        add_deps("platform_backend")
        add_files("../tests/platform-linux-clipboard-tests.cc")
        add_tests("helpers", {group = "platform-release", timeout = 20})
        if has_config("nxr_platform_linux_x11_tests") then
            add_tests("x11", {group = "platform-linux-x11", timeout = 35, runargs = {"--x11"}})
        end
        if has_config("nxr_platform_linux_input_tests") then
            add_tests("x11_input", {group = "platform-linux-x11", timeout = 20, runargs = {"--input-x11"}})
        end
    target_end()

    target("platform_linux_tray_tests")
        set_kind("binary")
        set_languages("cxx20")
        set_default(false)
        add_deps("platform_backend")
        add_rules("nxr.platform.linux-tray")
        add_files("../tests/platform-linux-tray-tests.cc")
        if get_config("nxr_platform_linux_tray") == "required" then
            add_tests("status_notifier", {group = "platform-release", timeout = 60,
                trim_output = true, pass_outputs = "StatusNotifier protocol and private bus integration passed"})
        else
            add_tests("status_notifier", {group = "platform-release", timeout = 60})
        end
    target_end()
end
