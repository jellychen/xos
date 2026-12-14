local backend = os.scriptdir()
target("request-animation-frame")
    on_load(function (target)
        local gtk
        if not target:is_cross() or os.getenv("PKG_CONFIG_SYSROOT_DIR") then
            local find_package = import("lib.detect.find_package")
            gtk = find_package("pkgconfig::gtk+-3.0", {system = true, external = true})
        end
        if not gtk then
            target:add("files", path.join(backend, "generic/backend.cc"))
            return
        end
        for _, file in ipairs({"backend.cc", "window.cc", "x11/move.cc",
                "x11/connection.cc", "wayland/connection.cc"}) do
            target:add("files", path.join(backend, "linux", file))
        end
        target:add("sysincludedirs", gtk.sysincludedirs or gtk.includedirs or {})
        target:add("linkdirs", gtk.linkdirs or {}, {public = true})
        target:add("links", gtk.links or {}, {public = true})
    end)
target_end()
