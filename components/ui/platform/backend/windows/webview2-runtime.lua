rule("xos.ui.webview2-runtime")
    on_load(function (target)
        import("core.project.config")
        local sdk = config.get("ui_webview2_sdk")
        if not target:is_plat("windows") or not sdk or sdk == "" then
            return
        end

        local architectures = {x86 = "x86", x64 = "x64", x86_64 = "x64", arm64 = "arm64"}
        local architecture = architectures[target:arch()]
        assert(architecture, "WebView2 has no loader for Windows " .. target:arch())
        local native = path.join(path.absolute(sdk), "build", "native")
        local headers = path.join(native, "include")
        local loader = path.join(native, architecture, "WebView2Loader.dll")
        assert(os.isfile(path.join(headers, "WebView2.h")),
            "--ui_webview2_sdk must point to an extracted Microsoft.Web.WebView2 SDK")
        assert(os.isfile(loader), "WebView2 SDK is missing the " .. architecture .. " loader: " .. loader)

        target:add("sysincludedirs", headers)
        target:add("defines", "NXR_UI_WEBVIEW2")
        target:data_set("xos.ui.webview2-loader", loader)
        target:add("installfiles", loader, {prefixdir = "bin", public = true})
    end)

    after_build(function (target)
        local loader = target:data("xos.ui.webview2-loader")
        if loader then
            os.cp(loader, path.join(target:targetdir(), "WebView2Loader.dll"),
                {copy_if_different = true})
        end
    end)
rule_end()
