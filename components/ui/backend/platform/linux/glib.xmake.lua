local wpe_enabled = XOS_UI_ENABLED_VIEWS.web_view

rule("xos.ui.linux-glib")
    on_load(function (target)
        local find_package = import("lib.detect.find_package")
        local sysroot = os.getenv("PKG_CONFIG_SYSROOT_DIR")
        local pkgconfig = os.getenv("PKG_CONFIG_LIBDIR")
        local target_pc = sysroot and sysroot ~= "" and sysroot ~= "/" and pkgconfig and pkgconfig ~= ""
        if not target_pc and (os.host() ~= "linux" or target:arch() ~= os.arch()) then
            return
        end

        local glib = find_package("pkgconfig::glib-2.0", {system = true, external = true})
        if glib then
            target:add("defines", "NXR_UI_LINUX_GLIB")
            target:add("sysincludedirs", glib.sysincludedirs or glib.includedirs or {})
            target:add("linkdirs", glib.linkdirs or {}, {public = true})
            target:add("links", glib.links or {}, {public = true})
            local gio = find_package("pkgconfig::gio-2.0", {system = true, external = true})
            if gio then
                target:add("defines", "NXR_UI_LINUX_GIO")
                target:add("sysincludedirs", gio.sysincludedirs or gio.includedirs or {})
                target:add("linkdirs", gio.linkdirs or {}, {public = true})
                target:add("links", gio.links or {}, {public = true})
            end
        end
        if wpe_enabled and glib and target:is_static() then
            local options = {system = true, external = true, require_version = ">=2.54.0"}
            local platform = find_package("pkgconfig::wpe-platform-2.0", options)
            local webkit = find_package("pkgconfig::wpe-webkit-2.0", options)
            if platform and webkit then
                target:add("defines", "NXR_UI_WPE")
                for _, package in ipairs({platform, webkit}) do
                    target:add("sysincludedirs", package.sysincludedirs or package.includedirs or {})
                    target:add("linkdirs", package.linkdirs or {}, {public = true})
                    target:add("links", package.links or {}, {public = true})
                end
            end
        end
    end)
rule_end()
