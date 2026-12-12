-- Share the GeoClue implementation with Unix targets that provide GIO.
local backend = path.directory(os.scriptdir())
target("location")
    on_load(function (target)
        local platform = target:values("location.platform")
        if platform ~= "haiku" and platform ~= "cygwin" then
            target:add("syslinks", "pthread", {public = true})
        end
        local gio
        if not target:is_cross() or os.getenv("PKG_CONFIG_SYSROOT_DIR") then
            local find_package = import("lib.detect.find_package")
            gio = find_package("pkgconfig::gio-2.0", {system = true, external = true})
        end
        if not gio then
            target:add("files", path.join(backend, "generic/position.cc"))
            return
        end
        target:add("files", path.join(backend, "linux/position.cc"))
        target:add("defines", "XOS_LOCATION_GEOCLUE")
        target:add("sysincludedirs", gio.sysincludedirs or gio.includedirs or {})
        target:add("linkdirs", gio.linkdirs or {}, {public = true})
        target:add("links", gio.links or {}, {public = true})
    end)
target_end()
