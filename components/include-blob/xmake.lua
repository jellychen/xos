if os.projectdir() == os.scriptdir() then
    set_project("include-blob")
end

local moduleDir = os.scriptdir()
local generator = path.join(moduleDir, "generate.py")

rule("include-blob")
    add_deps("c++")
    add_orders("include-blob", "c++.build.modules.builder")

    on_load(function (target)
        local files = target:extraconf("rules", "include-blob", "files")
        for _, input in ipairs(table.wrap(files)) do
            assert(type(input) == "string" and #input > 0,
                   "include-blob: files must contain file paths")
            target:add("files", path.absolute(input, target:scriptdir()), {rule = "include-blob"})
        end
    end)

    on_config(function (target)
        import("core.cache.detectcache")
        import("core.project.project")
        import("core.tool.compiler")

        -- Check the target assembler once per set of flags, without executing target code.
        local function detect_backend()
            local format
            if target:is_plat("macosx", "iphoneos", "watchos", "appletvos", "applexros") then
                format = "macho"
            elseif target:is_plat("linux", "android", "bsd") then
                format = "elf"
            end
            if not format or not target:has_tool("as", "clang", "gcc") then
                return "cpp"
            end

            local probe = path.join(moduleDir, "check-incbin.S")
            local opt = {target = target, sourcekind = "as",
                         configs = {defines = {"XOS_INCLUDE_BLOB_" .. format:upper()}}}
            local key = compiler.compcmd(probe, "probe.o", opt) .. os.mtime(probe)
            local backend = detectcache:get2("include-blob", key)
            if not backend then
                local object = os.tmpfile() .. ".o"
                backend = try {function ()
                    compiler.compile(probe, object, opt)
                    return format
                end} or "cpp"
                os.tryrm(object)
                detectcache:set2("include-blob", key, backend)
            end
            return backend
        end

        local root = path.join(target:autogendir(), "rules", "include-blob")
        target:add("includedirs", root, path.join(moduleDir, "../.."))

        -- xmake normally drops unmatched file entries. Keep missing assets from leaving stale views.
        for _, input in ipairs(target:get("files") or {}) do
            if target:extraconf("files", input, "rule") == "include-blob" then
                assert(os.isfile(input), "include-blob: missing input file " .. input)
            end
        end

        local scope = (project.name() or "") .. "::" .. target:fullname()
        local names = {}
        local assets = {}
        local batch = target:sourcebatches()["include-blob"]
        if not batch then
            return
        end
        local native
        for _, input in ipairs(batch.sourcefiles) do
            local config = target:fileconfig(input)
            local name = config.blob
            if name == nil then
                local stem = path.filename(input):gsub("^(.+)%.[^.]*$", "%1")
                local words = {}
                for word in stem:gmatch("[A-Za-z0-9]+") do
                    table.insert(words, word:sub(1, 1):upper() .. word:sub(2))
                end
                name = table.concat(words)
                if name:match("^[0-9]") then
                    name = "Asset" .. name
                end
            end
            assert(type(name) == "string" and name:match("^[A-Z][A-Za-z0-9]*$"),
                   "include-blob: set blob to a PascalCase name for " .. input)
            local nameKey = name:lower()
            if names[nameKey] then
                raise("include-blob: %s and %s both use '%s'. Set blob to a unique name.",
                      names[nameKey], input, name)
            end
            names[nameKey] = input

            local backend = "cpp"
            if not config.blob_portable then
                native = native or detect_backend()
                backend = native
            end

            local stem = path.join(root, "include-blob", name)
            local source = stem .. (backend == "cpp" and ".cc" or ".S")
            local object = target:objectfile(source)
            assets[input] = {
                name = name,
                scope = scope,
                backend = backend,
                alignment = tostring(config.blob_alignment or 64),
                root = root,
                header = stem .. ".h",
                source = source,
                object = object
            }
            table.insert(target:objectfiles(), object)
        end
        target:data_set("include-blob.assets", assets)

        -- Supply the required standard where the project has no C++ language setting.
        for _, language in ipairs(table.wrap(target:get("languages"))) do
            if language:find("xx", 1, true) or language:find("++", 1, true) then
                return
            end
        end
        target:add("languages", "cxx20")
    end)

    on_preparecmd_file(function (target, batchcmds, input, opt)
        import("lib.detect.find_tool")

        local assets = assert(target:data("include-blob.assets"),
                              'include-blob: add add_rules("include-blob") to the target')
        local asset = assets[input]
        local python = find_tool("python3") or find_tool("python")
        assert(python, "include-blob: Python 3.8 or later is required on the build host")
        batchcmds:show_progress(opt.progress, "embedding %s", input)
        local args = {
            path(generator), path(path.absolute(input)), "--name", asset.name,
            "--output-dir", path(asset.root),
            "--backend", asset.backend, "--alignment", asset.alignment, "--scope", asset.scope
        }
        -- Probe pointer width only for inputs large enough to exceed a 32-bit array limit.
        if asset.backend == "cpp" and os.filesize(input) >= 0x7fffffff and
           tonumber(target:check_sizeof("void*") or "") == 4 then
            table.insert(args, "--target-32bit")
        end
        batchcmds:vrunv(python.program, args)
        batchcmds:add_depfiles(input, generator)
        batchcmds:add_depvalues(asset.backend, asset.alignment, asset.scope)
        batchcmds:set_depcache(target:dependfile(asset.source))
        batchcmds:set_depmtime(os.isfile(asset.header) and os.mtime(asset.source) or 0)
    end)

    on_buildcmd_file(function (target, batchcmds, input, opt)
        import("core.tool.compiler")

        local asset = target:data("include-blob.assets")[input]
        local kind = asset.backend == "cpp" and "cxx" or "as"
        local tool = compiler.load(kind, {target = target})
        local _, args = tool:compargv(asset.source, asset.object, {target = target})
        batchcmds:show_progress(opt.progress, "compiling embedded %s", input)
        batchcmds:compile(asset.source, asset.object, {sourcekind = kind})
        batchcmds:add_depfiles(asset.source)
        if kind == "cxx" then
            batchcmds:add_depfiles(path.join(moduleDir, "system-support.h"),
                                   path.join(moduleDir, "../../common/types/system-support.h"))
        end
        batchcmds:add_depvalues(tool:program(), table.concat(args, "\n"))
        batchcmds:set_depcache(target:dependfile(asset.object))
        batchcmds:set_depmtime(os.mtime(asset.object))
    end)
