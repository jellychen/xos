local standalone = os.projectdir() == os.scriptdir()
if standalone then
    set_project("xos_sensors")
    set_xmakever("3.0.0")
    add_rules("mode.debug", "mode.release")
    option("target_os")
        set_default("")
        set_showmenu(true)
        set_description("Select an OS for the generic cross compiler")
    option_end()
end

option("sensors_portable")
    set_default(false)
    set_showmenu(true)
    set_description("Build the sensor API with an application-supplied provider")
option_end()

local target_os = get_config("target_os")
local function targets(...)
    return is_plat(...) or (is_plat("cross") and table.contains({...}, target_os))
end

local wasi = targets("wasi") or table.contains(table.wrap(get_config("toolchain")), "wasi")

target("sensors")
    set_kind("static")
    set_basename("xos_sensors")
    set_languages("cxx20")
    set_exceptions(wasi and "no-cxx" or "cxx")
    add_includedirs("../..", {public = true})
    add_headerfiles("(backend.h)", "(compass.h)", "(error.h)", "(humidity.h)", "(kind.h)",
        "(light-level.h)", "(options.h)", "(orientation.h)", "(pressure.h)", "(range.h)",
        "(reader.h)", "(reading.h)", "(sensor-info.h)", "(sensor.h)", "(sensors.h)",
        "(subscription.h)", "(system-support.h)", "(vector.h)", {prefixdir = "components/sensors"})
    add_headerfiles("../../common/types/(result.h)", "../../common/types/(system-support.h)",
        {prefixdir = "common/types"})
    add_files("*.cc", "backend/conversion.cc", "backend/derived-reader.cc",
        "backend/system-backend.cc")

    if wasi or has_config("sensors_portable") then
        add_files("backend/portable/backend.cc")
    elseif targets("android") then
        add_defines("XOS_SENSORS_NATIVE")
        add_files("backend/android/backend.cc")
        add_syslinks("android", {public = true})
    elseif targets("iphoneos", "ios") then
        add_defines("XOS_SENSORS_NATIVE", "XOS_SENSORS_UIKIT")
        add_files("backend/ios/*.mm", "backend/apple/motion.mm", {mxxflags = "-fobjc-arc"})
        add_files("backend/sample-queue.cc")
        add_frameworks("CoreMotion", "Foundation", "UIKit", {public = true})
    elseif targets("watchos") then
        add_defines("XOS_SENSORS_PARTIAL")
        add_files("backend/watchos/backend.mm", "backend/apple/motion.mm", {mxxflags = "-fobjc-arc"})
        add_files("backend/sample-queue.cc")
        add_frameworks("CoreMotion", "Foundation", {public = true})
    elseif targets("macosx", "macos") then
        add_defines("XOS_SENSORS_MACOS")
        add_files("backend/macos/*.mm", {mxxflags = "-fobjc-arc"})
        add_files("backend/sample-queue.cc")
        add_frameworks("CoreMotion", "Foundation", {public = true})
    elseif targets("linux") then
        add_defines("XOS_SENSORS_NATIVE")
        add_files("backend/linux/backend.cc")
        add_syslinks("pthread", {public = true})
    elseif targets("windows") then
        on_load(function (target)
            if target:has_tool("cxx", "cl", "clang_cl") then
                target:add("files", path.join(target:scriptdir(), "backend/windows/backend.cc"))
                target:add("defines", "XOS_SENSORS_NATIVE", "NOMINMAX", "WIN32_LEAN_AND_MEAN")
                target:add("syslinks", "windowsapp", "runtimeobject", {public = true})
            else
                target:add("files", path.join(target:scriptdir(), "backend/portable/backend.cc"))
            end
        end)
    elseif targets("harmony", "harmonyos", "ohos") then
        add_defines("XOS_SENSORS_NATIVE")
        add_files("backend/harmonyos/backend.cc", "backend/sample-queue.cc")
        add_syslinks("ohsensor", {public = true})
    elseif targets("wasm", "emscripten") then
        add_defines("XOS_SENSORS_PARTIAL")
        add_files("backend/web/backend.cc")
        add_ldflags("-sASYNCIFY", {public = true, force = true})
    else
        add_files("backend/portable/backend.cc")
    end
target_end()

if standalone then
    includes("../../benchmark/sensors/xmake.lua")
end
