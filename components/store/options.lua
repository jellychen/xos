includes("targets.lua")

option("store_stub")
    set_default(false)
    set_showmenu(true)
    set_description("Build storage support queries without native database dependencies")
option_end()

function xos_store_build(engine)
    local plat = get_config("plat") or os.host()
    local platform = xos_common_platform(plat, get_config("target_os"), get_config("toolchain"))
    return xos_store_target(platform, plat, engine, has_config("store_stub"))
end

-- Keep direct SDK consumers in sync with add_deps(), including query-only builds.
function xos_store_export_backend(name, native, directory, template)
    local configdir = "$(builddir)/$(plat)/$(arch)/$(mode)/store-include"
    local feature = "XOS_STORE_HAS_" .. name:upper()
    local filename = name .. "-backend.h"
    local enabled = native and 1 or 0
    add_defines(feature .. "=" .. enabled, {public = true})
    set_configdir(configdir)
    set_configvar("STORE_FEATURE", feature)
    set_configvar("STORE_ENABLED", enabled)
    set_configvar("STORE_HEADER", filename)
    add_configfiles(template, {prefixdir = directory, filename = filename})
    add_headerfiles(configdir .. "/(" .. directory .. "/" .. filename .. ")")
end
