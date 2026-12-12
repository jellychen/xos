-- The target SDK must supply both the multicast implementation and its runtime libraries.
local optional = {"bsd", "freebsd", "netbsd", "openbsd", "dragonfly",
    "solaris", "aix", "haiku", "cygwin"}

function xos_lanhello_target(platform, stub, has_posix)
    local system = platform.system
    local links = {}
    if platform.windows then
        links = {"ws2_32", "iphlpapi", "bcrypt"}
    elseif system == "haiku" then
        links = {"network"}
    elseif system == "solaris" then
        links = {"pthread", "socket", "nsl"}
    elseif system == "aix" then
        links = {"pthread", "ifaddrs"}
    elseif system == "android" then
        links = {"dl"}
    elseif platform.pthread or system == "cygwin" then
        links = {"pthread"}
    end

    -- watchOS declares BSD sockets but does not support networking through them.
    local probe = not stub and table.contains(optional, system)
    local portable = platform.portable or (probe and not has_posix)
    return {
        platform = platform,
        links = links,
        probe = probe,
        portable = portable,
        native = not portable and system ~= "watchos" and not stub
    }
end
