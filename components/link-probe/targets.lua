-- Use the target ABI to select a Link Probe backend or the dependency-free stub.
function xos_link_probe_target(normalize, plat, target_os, toolchains, stub, has_backend)
    local aliases = {darwin = "macos", xros = "visionos", posix = "bsd"}
    local name = (target_os or ""):lower():gsub("[%s_/%-]", "")
    local platform = normalize(aliases[plat] or plat, aliases[name] or name, toolchains)
    if stub then
        return {platform = platform}
    end

    local backend, probe
    if platform.windows then
        backend = "windows"
    elseif platform.epoll then
        backend = "linux"
    elseif platform.apple then
        backend = "darwin"
    elseif platform.system == "harmony" then
        probe = "linux"
    elseif table.contains({"bsd", "freebsd", "netbsd", "openbsd", "dragonfly"}, platform.system) then
        probe = "bsd"
    end
    if probe and has_backend then
        backend = probe
    end
    return {platform = platform, backend = backend, probe = probe}
end
