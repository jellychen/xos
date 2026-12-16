if os.projectdir() == os.scriptdir() then
    set_project("printer-slicer")
end

option("printer_slicer_glm_include")
    set_showmenu(true)
    set_description("Use an installed GLM include directory for printer-slicer")
option_end()

option("printer_slicer_physics")
    set_default(true)
    set_showmenu(true)
    set_description("Build calibrated support mechanics")
option_end()

option("printer_slicer_core")
    set_default(true)
    set_showmenu(true)
    set_description("Build the slicing core when the target runtime supports it")
option_end()

option("printer_slicer_threads")
    set_default(true)
    set_showmenu(true)
    set_description("Use parallel layer processing when available")
option_end()

includes("../../common/platform.lua")
local platform = xos_common_platform(get_config("plat") or os.host(), get_config("target_os"),
    get_config("toolchain"))
local emscripten = platform.system == "emscripten"
local pthread = platform.pthread or platform.system == "cygwin" or is_plat("mingw")

option("printer_slicer_has_runtime")
    set_showmenu(false)
    set_languages("cxx20")
    if is_plat("windows") then
        add_cxxflags("/EHsc", {tools = {"cl", "clang_cl"}})
    elseif emscripten then
        add_cxxflags("-fexceptions", {force = true})
        add_ldflags("-fexceptions", {force = true})
    end
    on_check(function (option)
        import("lib.detect.check_cxxsnippets")
        local source = io.readfile(path.join(os.scriptdir(), "runtime-check.cc.in"))
        -- Require successful linkage without running a foreign executable.
        local available = check_cxxsnippets(source, {target = option, binary_match = "."})
        option:enable(available)
    end)
option_end()

option("printer_slicer_has_threads")
    set_showmenu(false)
    set_languages("cxx20")
    if pthread then
        add_syslinks("pthread")
    end
    on_check(function (option)
        import("lib.detect.check_cxxsnippets")
        local source = io.readfile(path.join(os.scriptdir(), "thread-check.cc.in"))
        local available = check_cxxsnippets(source, {target = option, binary_match = "."})
        option:enable(available)
    end)
option_end()

local glm_include = get_config("printer_slicer_glm_include")
if not glm_include then
    add_requires("glm 1.0.3", {configs = {header_only = true}})
end

target("printer-slicer")
    set_kind("static")
    set_languages("cxx20")
    add_includedirs("../..", {public = true})
    add_headerfiles("(slicer.h|system-support.h|stop-token.h|printer-slicer.h|print-host.h|printer-profile.h|filament-profile.h|process-profile.h|machine-profile.h|pipeline.h|mesh-view.h|slice-options.h|slice-error.h|layer.h|toolpath.h|contour.h|gcode.h|motion-profile.h|triangle.h|support-mode.h|support-contact.h|support-material.h|tree-support-mechanics.h|gcode-options.h|support-timing.h|support-profile.h|original-mesh.h|sliced-model.h|layer-record.h|preview-mesh.h|preview-options.h|preview-layer-range.h)",
                    {prefixdir = "components/printer-slicer"})
    add_headerfiles("physics/(support-mechanics.h)", {prefixdir = "components/printer-slicer/physics"})
    add_headerfiles("hosts/(http-print-host.h)", {prefixdir = "components/printer-slicer/hosts"})
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    add_files("slicer.cc", "sliced-model.cc", "system-support.cc")
    if platform.windows then
        add_defines("NOMINMAX", {public = true})
    end
    if has_config("printer_slicer_core") and has_config("printer_slicer_has_runtime") then
        if is_plat("windows") then
            set_exceptions("cxx")
        elseif emscripten then
            add_cxxflags("-fexceptions", {public = true, force = true})
            add_ldflags("-fexceptions", "-sALLOW_MEMORY_GROWTH=1", "-sABORTING_MALLOC=0",
                {public = true, force = true})
        end
        if has_config("printer_slicer_threads") and has_config("printer_slicer_has_threads") and
            platform.system ~= "wasi" and platform.system ~= "generic" then
            add_defines("PRINTER_SLICER_HAS_THREADS")
            if pthread then
                add_syslinks("pthread", {public = true})
            end
        end
        add_files("hosts/http-print-host.cc")
        if has_config("printer_slicer_physics") then
            add_files("physics/web-section-load.cc", "physics/tree-section-load.cc", "physics/tree-load-path.cc")
        else
            add_defines("PRINTER_SLICER_WITHOUT_PHYSICS")
            add_files("physics/unavailable.cc")
        end
        add_files("printer-slicer.cc", "printer-profile.cc", "print-host.cc", "support-profile.cc", "physics/support-mechanics.cc", "mesh/*.cc", "passes/layer-plan/*.cc", "passes/contours/*.cc", "geometry/*.cc",
                  "passes/walls/*.cc", "passes/infill/*.cc", "passes/supports/*.cc", "formats/*.cc", "preview/*.cc")
    else
        add_defines("PRINTER_SLICER_UNSUPPORTED")
        add_files("unsupported.cc")
    end
    if glm_include then
        add_sysincludedirs(glm_include, {public = true})
    else
        add_packages("glm", {public = true})
    end
target_end()
