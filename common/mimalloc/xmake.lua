includes("package.lua")

local wasi = is_plat("wasi") or (is_plat("wasm", "cross") and
    (get_config("target_os") == "wasi" or table.contains(table.wrap(get_config("toolchain")), "wasi")))
local emscripten = is_plat("wasm") and not wasi
local elf_override = is_plat("linux", "bsd")
local supports_override = is_plat("macosx", "windows") or elf_override or emscripten or wasi
local override_mode = get_config("mimalloc_override") or "auto"
local override = supports_override and override_mode ~= "off"
local shared = override and is_plat("windows", "macosx")

local upstream = {shared = shared, override = override, wasi = wasi}
if is_plat("macosx", "iphoneos", "watchos", "appletvos", "applexros") then
    -- Device and simulator archives may have the same architecture and cannot share a cache entry.
    upstream.sdk_variant = table.concat({get_config("appledev") or "",
        get_config("target_minver") or "", get_config("xcode_sdkver") or ""}, ":")
elseif is_plat("android") then
    upstream.sdk_variant = tostring(get_config("ndk_sdkver") or "")
end
if is_plat("windows") and shared then
    includes("windows-runtime.lua")
    upstream.runtimes = "MD"
end
add_requires("xos_mimalloc_upstream 3.7.2", {system = false, configs = upstream})

target("mimalloc")
    set_kind("static")
    set_basename("xos_mimalloc")
    set_languages("cxx20")
    set_exceptions((wasi or emscripten) and "no-cxx" or "cxx")
    add_files("allocator.cc", "heap.cc", "memory-resource.cc")
    add_headerfiles("(mimalloc.h)", "(allocator.h)", "(heap.h)", "(memory-resource.h)",
                    "(stl-allocator.h)",
                    {prefixdir = "common/mimalloc"})
    add_includedirs("../..", {public = true})
    add_packages("xos_mimalloc_upstream")
    if override then
        add_defines("COMMON_MIMALLOC_OVERRIDES_MALLOC", {interface = true})
    end

    on_load(function (target)
        assert(override_mode ~= "required" or override,
               "mimalloc cannot replace the standard allocator on " .. target:plat())
        if shared and target:is_plat("macosx") then
            local dependency = target:pkg("xos_mimalloc_upstream")
            if dependency and dependency:enabled() then
                target:add("rpathdirs", path.join(dependency:get("installdir"), "lib"),
                           {interface = true})
            end
        end
    end)

    -- Keep the upstream allocator linked even if no wrapper function is referenced.
    if override and is_plat("macosx") then
        add_ldflags("-Wl,-u,_mi_version", {interface = true, force = true})
        add_rpathdirs("@executable_path/../lib", {interface = true, installonly = true})
    elseif override and (elf_override or emscripten or wasi) then
        add_ldflags("-Wl,--undefined=mi_version", {interface = true, force = true})
    elseif override and is_plat("windows") then
        set_policy("build.c++.msvc.runtime", "MD")
        local symbol = is_arch("x86") and "_mi_version" or "mi_version"
        add_ldflags("-include:" .. symbol, {interface = true, force = true})
    end

    if emscripten then
        add_ldflags("-sALLOW_MEMORY_GROWTH=1", {interface = true, force = true})
    end
target_end()
