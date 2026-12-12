-- Keep distinct build profiles for systems sharing a target ABI.
-- Common handles unknown cross targets, WASI precedence and the BSD variants.
function xos_sensors_platform(plat, target_os, toolchains, resolve)
    local requested = (target_os or ""):lower():gsub("[%s_/%-]", "")
    local aliases = {
        iphonesimulator = "ios", watchsimulator = "watchos", appletvsimulator = "tvos",
        xros = "visionos", xrsimulator = "visionos"
    }
    requested = requested == "wasm" and "emscripten" or aliases[requested] or requested
    local target = resolve(aliases[plat] or plat, requested, toolchains)
    if target.system == "android" and (plat == "wearos" or requested == "wearos") then
        return "wearos", target
    elseif target.system == "ios" and (plat == "ipados" or requested == "ipados") then
        return "ipados", target
    elseif target.system == "harmony" then
        return "harmonyos", target
    end
    return target.system, target
end
