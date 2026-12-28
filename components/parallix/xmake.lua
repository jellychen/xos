target("parallix")
    set_kind("static")
    set_languages("cxx20")
    add_cxxflags("-ffp-contract=off", {tools = {"clangxx", "gxx"}})
    add_cxxflags("/fp:strict", {tools = "cl"})
    add_includedirs("..", {public = true})
    add_headerfiles("(**.h)", {prefixdir = "parallix"})
    add_files("core/*.cc", "core/ir/*.cc", "core/ir/opt/*.cc", "core/nodes/*.cc")
    add_files("backend/cpu/execute.cc", "backend/directx-12/hlsl.cc")
    if is_plat("macosx", "linux") then
        add_files("backend/cpu-jit-llvm/*.cc")
        add_defines("PARALLIX_HAS_CPP_JIT_LLVM", {public = true})
        if is_plat("linux") then
            add_syslinks("dl", {public = true})
        end
    end
    if XOS_COMPONENTS.asm and get_config("asm") ~= false then
        add_deps("asm")
        add_files("backend/cpu-jit/*.cc")
        add_defines("PARALLIX_HAS_CPU_JIT", {public = true})
    end
    add_files("backend/cuda/source.cc", "backend/metal/msl.cc")
    add_files("backend/vulkan/spirv.cc", "backend/webgpu/wgsl.cc")
    if is_plat("windows", "mingw") then
        add_files("backend/directx-12/execute.cc")
        add_defines("PARALLIX_HAS_DIRECTX_12", {public = true})
        add_syslinks("d3d12", "dxgi", is_plat("mingw") and "d3dcompiler_47" or "d3dcompiler", {public = true})
    end
    if has_config("parallix_vulkan") then
        add_files("backend/vulkan/execute.cc", "backend/vulkan/storage.cc", "backend/vulkan/submission.cc")
        add_defines("PARALLIX_HAS_VULKAN", {public = true})
        local headers = get_config("vulkan_headers") or ""
        local libdir = get_config("vulkan_libdir") or ""
        local sdk = os.getenv("VULKAN_SDK") or ""
        if sdk ~= "" then
            if headers == "" then
                headers = path.join(sdk, is_plat("windows") and "Include" or "include")
            end
            if libdir == "" then
                libdir = path.join(sdk, is_plat("windows") and "Lib" or "lib")
            end
        end
        if headers and headers ~= "" then
            add_sysincludedirs(headers)
        end
        if libdir and libdir ~= "" then
            add_linkdirs(libdir, {public = true})
            if is_plat("macosx", "linux") then
                add_rpathdirs(libdir, {public = true})
            end
        end
        -- MoltenVK exports vkGetInstanceProcAddr directly. Keep explicit loader-only SDKs usable.
        local library = is_plat("windows") and "vulkan-1" or "vulkan"
        if is_plat("macosx") and (libdir == "" or os.isfile(path.join(libdir, "libMoltenVK.dylib"))) then
            library = "MoltenVK"
            add_defines("PARALLIX_MOLTENVK")
        end
        add_links(library, {public = true})
    end
    add_files("backend/opencl/source.cc", "backend/hip/source.cc")
    if has_config("parallix_opencl") then
        add_defines("PARALLIX_HAS_OPENCL", {public = true})
        add_files("backend/opencl/execute.cc")
        if is_plat("macosx") then
            add_frameworks("OpenCL", {public = true})
        else
            add_links("OpenCL", {public = true})
        end
    end
    local openvino = get_config("parallix_openvino")
    if openvino and openvino ~= "" then
        add_files("backend/openvino/execute.cc")
        add_defines("PARALLIX_HAS_OPENVINO", {public = true})
        add_sysincludedirs(path.join(openvino, "include"))
        local ovlib = path.join(openvino, "lib")
        if os.isdir(path.join(openvino, "libs")) then
            ovlib = path.join(openvino, "libs")
        elseif os.isdir(path.join(ovlib, "intel64", "Release")) then
            ovlib = path.join(ovlib, "intel64", "Release")
        elseif os.isdir(path.join(ovlib, "intel64")) then
            ovlib = path.join(ovlib, "intel64")
        elseif os.isdir(path.join(ovlib, "arm64")) then
            ovlib = path.join(ovlib, "arm64")
        end
        add_linkdirs(ovlib, {public = true})
        add_links("openvino", {public = true})
        if is_plat("macosx", "linux") then
            add_rpathdirs(ovlib, {public = true})
        end
    end
    if has_config("parallix_apple_ml") and is_plat("macosx", "iphoneos") then
        add_files("backend/core-ml/model.cc", "backend/core-ml/*.mm", "backend/mps-graph/*.mm", "backend/bnns/*.mm")
        add_defines("PARALLIX_HAS_CORE_ML", "PARALLIX_HAS_MPS_GRAPH", "PARALLIX_HAS_BNNS", {public = true})
        add_frameworks("CoreML", "MetalPerformanceShadersGraph", "MetalPerformanceShaders", "Accelerate", {public = true})
    end
    add_files("backend/level-zero/source.cc")
    if has_config("parallix_level_zero") then
        add_files("backend/level-zero/compile.cc", "backend/level-zero/execute.cc")
        add_defines("PARALLIX_HAS_LEVEL_ZERO", {public = true})
        add_links("ze_loader", "ocloc", {public = true})
    end
    local rocm = get_config("parallix_hip")
    if rocm and rocm ~= "" then
        add_files("backend/hip/compile.cc", "backend/hip/execute.cc")
        add_defines("PARALLIX_HAS_HIP", {public = true})
        add_defines("__HIP_PLATFORM_AMD__")
        add_sysincludedirs(path.join(rocm, "include"))
        add_linkdirs(path.join(rocm, "lib"), {public = true})
        add_links("amdhip64", "hiprtc", {public = true})
        if is_plat("linux") then
            add_rpathdirs(path.join(rocm, "lib"), {public = true})
        end
    end
    local cuda = get_config("parallix_cuda")
    if cuda and cuda ~= "" then
        add_files("backend/cuda/nvrtc.cc", "backend/cuda/execute.cc")
        add_defines("PARALLIX_HAS_CUDA", {public = true})
        add_sysincludedirs(path.join(cuda, "include"))
        if is_plat("windows") then
            add_linkdirs(path.join(cuda, "lib/x64"), {public = true})
        else
            add_linkdirs(path.join(cuda, "lib64"), path.join(cuda, "lib64/stubs"), {public = true})
        end
        add_links("cuda", "nvrtc", {public = true})
    end
    if is_plat("linux") then
        add_syslinks("pthread", {public = true})
    end
    if is_plat("wasm") then
        add_cxxflags("-fexceptions", {force = true})
    end
    if is_plat("macosx", "iphoneos") then
        add_files("backend/metal/execute.mm")
        add_mxflags("-fobjc-arc", {force = true})
        add_frameworks("Foundation", "Metal", {public = true})
        add_defines("PARALLIX_HAS_METAL", {public = true})
    end
    local dawn = get_config("dawn_root")
    local build = get_config("dawn_build")
    if dawn and dawn ~= "" and is_plat("macosx", "windows", "linux") then
        add_files("backend/webgpu/execute.cc")
        add_defines("PARALLIX_HAS_WEBGPU", {public = true})
        add_sysincludedirs(path.join(dawn, "include"))
        if build and build ~= "" then
            add_defines("PARALLIX_DAWN_COMBINED")
            add_sysincludedirs(path.join(build, "gen/include"))
            add_linkdirs(build, {public = true})
            add_links("dawn_combined", {public = true})
        else
            add_linkdirs(path.join(dawn, "lib"), {public = true})
            add_links("webgpu_dawn", {public = true})
        end
        if is_plat("macosx") then
            add_frameworks("QuartzCore", "IOKit", "IOSurface", "CoreGraphics", "CoreFoundation", {public = true})
        elseif is_plat("linux") then
            add_syslinks("dl", {public = true})
        end
    end
target_end()
