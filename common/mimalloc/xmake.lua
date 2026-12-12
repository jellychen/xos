if not xos_common_platform then
    includes("../platform.lua")
end
includes("targets.lua")
includes("package.lua")

local override_mode = get_config("mimalloc_override")
local plat = get_config("plat") or os.host()
local common = xos_common_platform(plat, get_config("target_os"), get_config("toolchain"))
local platform = xos_mimalloc_platform(plat, common.system, override_mode)
XOS_MIMALLOC_PLATFORM = platform
local upstream = {shared = platform.shared, override = platform.override, target_system = platform.system}
if is_plat("macosx", "iphoneos", "watchos", "appletvos", "applexros") then
    -- Device and simulator archives may have the same architecture and cannot share a cache entry.
    upstream.sdk_variant = table.concat({get_config("appledev") or "",
        get_config("target_minver") or "", get_config("xcode_sdkver") or ""}, ":")
elseif is_plat("android") then
    upstream.sdk_variant = tostring(get_config("ndk_sdkver") or "")
elseif is_plat("cross", "harmony") then
    -- Different sysroots may supply incompatible C runtimes for the same CPU.
    upstream.sdk_variant = table.concat({get_config("target_os") or "", get_config("sdk") or "",
        get_config("cross") or "", get_config("bindir") or ""}, ":")
end
if is_plat("windows") and platform.shared then
    includes("windows-runtime.lua")
    upstream.runtimes = "MD"
end
add_requires("xos_mimalloc_upstream 3.7.2", {system = false, configs = upstream})

target("mimalloc")
    set_kind("static")
    set_basename("xos_mimalloc")
    set_languages("cxx20")
    set_exceptions(platform.wasm and "no-cxx" or "cxx")
    add_files("allocator.cc", "heap.cc", "memory-resource.cc")
    add_headerfiles("(mimalloc.h)", "(allocator.h)", "(heap.h)", "(memory-resource.h)",
                    "(stl-allocator.h)",
                    {prefixdir = "common/mimalloc"})
    add_includedirs("../..", {public = true})
    add_packages("xos_mimalloc_upstream")
    if platform.override then
        add_defines("COMMON_MIMALLOC_OVERRIDES_MALLOC", {interface = true})
    end

    on_load(function (target)
        assert(override_mode ~= "required" or platform.override,
               "mimalloc cannot replace the standard allocator on " .. platform.system ..
               " (" .. target:plat() .. "). Use --mimalloc_override=auto for explicit allocation.")
        if platform.shared and target:is_plat("macosx") then
            local dependency = target:pkg("xos_mimalloc_upstream")
            if dependency and dependency:enabled() then
                target:add("rpathdirs", path.join(dependency:get("installdir"), "lib"),
                           {interface = true})
            end
        end
    end)

    -- Keep the upstream allocator linked even if no wrapper function is referenced.
    if platform.shared and is_plat("macosx") then
        add_ldflags("-Wl,-u,_mi_version", {interface = true, force = true})
        add_rpathdirs("@executable_path/../lib", {interface = true, installonly = true})
    elseif platform.override and platform.elf then
        add_ldflags("-Wl,-u,mi_version", {interface = true, force = true})
    elseif platform.override and platform.wasm then
        add_ldflags("-Wl,--undefined=mi_version", {interface = true, force = true})
    elseif platform.shared and is_plat("windows") then
        set_policy("build.c++.msvc.runtime", "MD")
        local symbol = is_arch("x86") and "_mi_version" or "mi_version"
        add_ldflags("-include:" .. symbol, {interface = true, force = true})
    end

    if platform.system == "Emscripten" then
        add_ldflags("-sALLOW_MEMORY_GROWTH=1", {interface = true, force = true})
    end
target_end()
