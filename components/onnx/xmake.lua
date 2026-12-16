if os.projectdir() == os.scriptdir() then
    set_project("onnx")
end

add_requires("onnx 1.18.0", {system = false, configs = {exceptions = true, registration = true}})

local inference = has_config("onnx_inference")
local runtime_root = get_config("onnx_runtime_root") or ""
local gpu = has_config("onnx_runtime_gpu")

if inference and runtime_root == "" then
    if gpu and not ((is_plat("windows") and is_arch("x64")) or
            (is_plat("linux") and is_arch("x86_64"))) then
        raise("onnx_runtime_gpu requires Windows or Linux x86-64. Use onnx_runtime_root for another SDK.")
    end
    add_requires("onnxruntime 1.22.0", {system = false, configs = {gpu = gpu}})
end

target("onnx")
    set_kind("static")
    -- The upstream ONNX package provides libonnx.
    set_basename("onnx_")
    set_languages("cxx20")
    add_includedirs("../..", {public = true})
    add_headerfiles("(onnx.h)", "(model.h)", "(error.h)", {prefixdir = "components/onnx"})
    add_headerfiles("../../common/types/(result.h)", {prefixdir = "common/types"})
    add_files("model.cc", "error.cc")
    add_packages("onnx", {public = true})

    if inference then
        add_defines("XOS_ONNX_HAS_RUNTIME=1", {public = true})
        add_headerfiles("(acceleration-mode.h)", "(provider-options.h)", "(session-options.h)",
                        "(float-tensor.h)", "(session.h)", "(tensor.h)",
                        "(inference-request.h)", "(inference-outputs.h)", "(tensor-view.h)",
                        "(operation-error.h)",
                        {prefixdir = "components/onnx"})
        add_files("execution-provider.cc", "inference-outputs.cc", "inference-request.cc",
                  "prediction.cc", "session.cc", "tensor.cc")
        if runtime_root == "" then
            add_packages("onnxruntime", {public = true})
        else
            local root = path.absolute(runtime_root, os.projectdir())
            local include = path.join(root, "include")
            if not os.isfile(path.join(include, "onnxruntime_cxx_api.h")) then
                include = path.join(include, "onnxruntime")
            end
            if not os.isfile(path.join(include, "onnxruntime_cxx_api.h")) then
                raise("ONNX Runtime SDK headers were not found under %s.", root)
            end
            local lib = path.join(root, "lib")
            if os.isdir(path.join(root, "lib64")) and not os.isdir(lib) then
                lib = path.join(root, "lib64")
            end
            add_sysincludedirs(include, {public = true})
            add_linkdirs(lib, {public = true})
            add_links("onnxruntime", {public = true})
            if not is_plat("windows", "mingw") then
                add_rpathdirs(lib, {public = true})
            end
        end
    end
target_end()
