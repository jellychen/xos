target("onnx_tests")
    set_kind("binary")
    set_default(false)
    add_deps("onnx")
    add_files("onnx-tests.cc")
    add_tests("onnx", {timeout = 60})

    local root = get_config("onnx_runtime_root") or ""
    if has_config("onnx_inference") and is_plat("windows", "mingw") and root ~= "" then
        root = path.absolute(root, os.projectdir())
        add_runenvs("PATH", path.join(root, "bin"), path.join(root, "lib"))
    end
target_end()
