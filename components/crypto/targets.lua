-- Use the target ABI even for cross builds. Portable targets never resolve a host SDK.
function xos_crypto_target(platform, backend, sdk, cross)
    local system = platform.system
    local links = {}
    if platform.windows then
        links = {"ws2_32", "advapi32", "crypt32", "user32", "bcrypt"}
    elseif system == "linux" then
        links = {"dl", "pthread"}
    elseif system == "android" or system == "harmony" then
        links = {"dl"}
    elseif system == "solaris" then
        links = {"socket", "nsl", "dl", "pthread"}
    elseif system == "haiku" then
        links = {"network"}
    elseif platform.pthread or system == "cygwin" then
        links = {"pthread"}
    end

    local candidate = not platform.portable and backend ~= "unsupported"
    -- For uncommon/cross targets check the SDK supplied by the toolchain directly.
    local package = candidate and not sdk and not cross and
        (platform.windows or system == "macos" or system == "linux" or
         system == "android" or system == "ios")
    return {system = system, package = package, probe = candidate and not package, links = links}
end
