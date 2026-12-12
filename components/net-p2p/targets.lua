-- Only request packages for platforms handled by the openssl3 package recipe.
-- Explicit cross toolchains must supply libraries for their own ABI.
local managed = {
    windows = true, mingw = true, macosx = true, linux = true, android = true,
    iphoneos = true, harmony = true, bsd = true
}

function xos_net_p2p_target(plat, platform, enabled, external)
    local system = platform.system
    local candidate = enabled and not platform.portable
    local package = candidate and not external and managed[plat] or false
    local native = candidate and (external or package) or false
    local links = {}
    if native then
        if platform.windows then
            links = {"ws2_32", "advapi32", "crypt32", "user32"}
        elseif system == "solaris" then
            links = {"socket", "nsl", "dl"}
        elseif system == "haiku" then
            links = {"network"}
        elseif system == "linux" or system == "android" or system == "harmony" then
            links = {"dl"}
        end
        if platform.pthread then
            table.insert(links, "pthread")
        end
    end
    return {
        system = system,
        native = native,
        managed = package,
        links = links,
        desktop = native and plat ~= "cross" and (platform.windows or system == "macos" or
            (platform.launch and system ~= "android" and system ~= "harmony")),
    }
end
