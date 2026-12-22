if os.projectdir() == os.scriptdir() then
    set_project("onnx")
    includes("options.lua")
    add_rules("mode.debug", "mode.release")
end

local model_root = get_config("onnx_model_root") or ""
if model_root == "" then
    add_requires("onnx 1.18.0", {system = false, configs = {exceptions = true, registration = true}})
elseif not is_plat("windows") then
    raise("onnx_model_root requires the Windows static SDK")
end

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
    if is_plat("windows") then
        add_cxxflags("/utf-8", {tools = "cl"})
        add_defines("NOMINMAX")
    end
    if model_root == "" then
        add_packages("onnx", {public = true})
    else
        local root = path.absolute(model_root, os.projectdir())
        for _, file in ipairs({"include/onnx/onnx_pb.h", "include/onnx/onnx-ml.pb.h",
                               "include/google/protobuf/message.h", "lib/onnx.lib",
                               "lib/onnx_proto.lib", "lib/libprotobuf.lib"}) do
            if not os.isfile(path.join(root, file)) then
                raise("ONNX SDK file missing: %s", path.join(root, file))
            end
        end
        add_defines("ONNX_ML", "ONNX_NAMESPACE=onnx", {public = true})
        add_sysincludedirs(path.join(root, "include"), {public = true})
        add_linkdirs(path.join(root, "lib"), {public = true})
        add_links("onnx", "onnx_proto", "libprotobuf", {public = true})
    end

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
            local lib = path.join(root, "lib")
            if is_plat("windows") and not os.isdir(include) and
                os.isfile(path.join(root, "build/native/include/onnxruntime_cxx_api.h")) then
                include = path.join(root, "build/native/include")
                lib = path.join(root, "runtimes", "win-" .. get_config("arch"), "native")
            end
            if not os.isfile(path.join(include, "onnxruntime_cxx_api.h")) then
                include = path.join(include, "onnxruntime")
            end
            if not os.isfile(path.join(include, "onnxruntime_cxx_api.h")) then
                raise("ONNX Runtime SDK headers were not found under %s.", root)
            end
            if os.isdir(path.join(root, "lib64")) and not os.isdir(lib) then
                lib = path.join(root, "lib64")
            end
            if is_plat("windows") and not os.isfile(path.join(lib, "onnxruntime.lib")) then
                raise("Missing ONNX Runtime import library under %s", lib)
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
