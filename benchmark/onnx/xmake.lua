target("onnx_tests")
    set_kind("binary")
    set_default(false)
    add_deps("onnx")
    add_files("onnx-tests.cc")
    add_tests("onnx", {run_timeout = 60000})

    local root = get_config("onnx_runtime_root") or ""
    if is_plat("windows") then
        add_cxxflags("/utf-8", {tools = "cl"})
    end
    if has_config("onnx_inference") and is_plat("windows") then
        -- System32 may contain an older onnxruntime.dll and precedes PATH in the loader search.
        after_build(function (target)
            local sdk = root
            if sdk == "" then
                sdk = target:dep("onnx"):pkg("onnxruntime"):installdir()
            end
            sdk = path.absolute(sdk, os.projectdir())
            for _, dir in ipairs({"bin", "lib", "lib64", "runtimes/win-" .. target:arch() .. "/native"}) do
                local native = path.join(sdk, dir)
                if os.isfile(path.join(native, "onnxruntime.dll")) then
                    os.cp(path.join(native, "onnxruntime*.dll"), target:targetdir())
                    return
                end
            end
        end)
    end
    if has_config("onnx_inference") and is_plat("windows", "mingw") and root ~= "" then
        root = path.absolute(root, os.projectdir())
        add_runenvs("PATH", path.join(root, "bin"), path.join(root, "lib"))
    end
target_end()
