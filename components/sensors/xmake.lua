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

includes("../../common/platform.lua")
includes("platform.lua")
local platform, runtime = xos_sensors_platform(get_config("plat") or os.host(),
    get_config("target_os"), get_config("toolchain"), xos_common_platform)

target("sensors")
    set_kind("static")
    set_basename("xos_sensors")
    set_languages("cxx20")
    set_values("sensors.platform", platform)
    set_exceptions(platform == "wasi" and "no-cxx" or "cxx")
    add_includedirs("../..", {public = true})
    add_headerfiles("(backend.h)", "(compass.h)", "(error.h)", "(humidity.h)", "(kind.h)",
        "(light-level.h)", "(options.h)", "(orientation.h)", "(pressure.h)", "(range.h)",
        "(reader.h)", "(reading.h)", "(reading-future.h)", "(sensor-info.h)", "(sensor.h)",
        "(sensors.h)", "(subscription.h)", "(system-support.h)", "(thread-model.h)", "(vector.h)",
        {prefixdir = "components/sensors"})
    add_headerfiles("../../common/types/(result.h)", "../../common/types/(system-support.h)",
        {prefixdir = "common/types"})
    add_files("*.cc", "backend/conversion.cc", "backend/derived-reader.cc",
        "backend/system-backend.cc")
    if standalone then
        before_build(function (target)
            -- Top-level files can finish before a backend creates the dependency directory.
            os.mkdir(target:dependir())
        end)
    end

    -- Runtime flags must also apply when testing the portable provider.
    if runtime.pthread then
        add_syslinks("pthread", {public = true})
    end
    if platform == "wasi" then
        add_cxxflags("-fno-exceptions", {force = true, public = true})
    elseif platform == "emscripten" then
        add_cxxflags("-fexceptions", {force = true, public = true})
        add_ldflags("-fexceptions", "-sASYNCIFY", {public = true, force = true})
    end
target_end()

local backend = has_config("sensors_portable") and "portable" or platform
includes("backend/" .. backend .. "/xmake.lua")

if standalone then
    includes("../../benchmark/sensors/xmake.lua")
end
