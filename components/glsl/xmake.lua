-- Keep the component usable both on its own and through the repository profile.
local standalone = os.projectdir() == os.scriptdir()
if standalone then
    set_project("glsl")
    set_version("0.1.0")
    set_xmakever("3.0.0")
    add_rules("mode.debug", "mode.release")
end
set_languages("c11", "cxx20")
if is_plat("wasm") then
    add_cxxflags("-fexceptions", {force = true})
end

local ast = "compiler/ast/"
local program = "compiler/program/"
local codegen = program .. "codegen/"
local emitter = codegen .. "emitter/"

-- Keep the frontend libraries independently linkable.
target("glsl-preprocesser")
    set_kind("static")
    if is_plat("windows") then
        add_defines("_CRT_SECURE_NO_WARNINGS")
    end
    add_includedirs("compiler/preprocesser", {public = true})
    add_files("compiler/preprocesser/*.cc")
    remove_files("compiler/preprocesser/pp-test.cc")

target("glsl-lexical")
    set_kind("static")
    add_includedirs("compiler/lexical", {public = true})
    add_files("compiler/lexical/*.cc")
    remove_files("compiler/lexical/lex-test.cc")

target("glsl-ir")
    set_kind("headeronly")
    add_includedirs(ast, {public = true})
    add_headerfiles(ast .. "ir-*.h")

for _, name in ipairs({"arena", "types"}) do
    target("glsl-ir-" .. name)
        set_kind("static")
        add_deps("glsl-ir")
        if name == "arena" then
            add_files(ast .. "ir-arena.cc")
        else
            add_files(ast .. "ir-value-type.cc", ast .. "ir-block-layout.cc")
        end
end

target("glsl-ast-bundle")
    set_kind("static")
    add_deps("glsl-ir-arena")
    add_includedirs(ast .. "bundle", {public = true})
    add_files(ast .. "bundle/bundle.cc", ast .. "bundle/file.cc", ast .. "bundle/topology.cc")
    add_headerfiles(ast .. "bundle/bundle.h")

target("glsl-parser")
    set_kind("static")
    add_deps("glsl-lexical", "glsl-ir-arena", "glsl-ir-types")
    add_includedirs("compiler/parser", {public = true})
    add_files("compiler/parser/sp-*.cc", "compiler/parser/parser-cxxwrap.cc")
    remove_files("compiler/parser/sp-test.cc")
    add_headerfiles("compiler/parser/parser-cxxwrap.h", "compiler/parser/sp-error.h")

target("glsl-opt")
    set_kind("static")
    add_deps("glsl-ir-arena")
    add_includedirs("compiler/opt", {public = true})
    add_files("compiler/opt/opt-*.cc")
    remove_files("compiler/opt/opt-test.cc")
    add_headerfiles("compiler/opt/opt-*.h")

target("glsl-program")
    set_kind("static")
    add_deps("glsl-ir-types")
    add_includedirs(program, {public = true})
    add_files(program .. "program*.cc")
    remove_files(program .. "program-test.cc")
    add_headerfiles(program .. "program*.h", codegen .. "codegen.h", codegen .. "literals.h")

target("glsl-compiler")
    set_kind("static")
    add_deps("glsl-opt", "glsl-parser", "glsl-preprocesser", "glsl-program")
    add_files("compiler/compiler.cc")
    add_headerfiles("compiler/compiler.h", "compiler/compile-options.h")
    add_includedirs("compiler", {public = true})

-- Generators consume the same typed program without linking external compilers.
for _, name in ipairs({"javascript", "cxx"}) do
    local folder = codegen .. name .. "/"
    target("glsl-codegen-" .. name)
        set_kind("static")
        add_deps("glsl-program")
        add_includedirs(folder, {public = true})
        add_files(folder .. name .. ".cc")
        add_headerfiles(folder .. name .. ".h", codegen .. "codegen.h")
end

target("glsl-spir-v")
    set_kind("static")
    add_deps("glsl-program")
    add_includedirs(emitter .. "spir-v", {public = true})
    add_files(emitter .. "spir-v/*.cc")
    add_headerfiles(emitter .. "spir-v/spirv-emitter.h")

target("glsl-source")
    set_kind("static")
    add_deps("glsl-program")
    add_files(emitter .. "*.cc", emitter .. "glsl/declarations.cc")

for _, name in ipairs({"glsl", "hlsl", "msl"}) do
    local folder = emitter .. name .. "/"
    target("glsl-" .. name)
        set_kind("static")
        add_deps("glsl-source")
        add_includedirs(folder, {public = true})
        add_files(folder .. name .. "-emitter.cc")
        add_headerfiles(folder .. name .. "-emitter.h")
end

-- Command-line tools and the optional Web Worker.
target("glsl-vk")
    set_kind("binary")
    set_default(false)
    set_rundir(os.projectdir())
    add_deps("glsl-compiler", "glsl-spir-v")
    add_files("compiler/vulkan-main.cc")

target("glsl-pp")
    set_kind("binary")
    set_rundir(os.projectdir())
    add_deps("glsl-preprocesser")
    add_files("compiler/preprocesser/pp-test.cc")

target("glsl-lex")
    set_kind("binary")
    add_deps("glsl-lexical")
    add_files("compiler/lexical/lex-test.cc")

-- Embed the offline viewer and derive display labels from the IR's enum definitions.
target("glsl-ast-inspector")
    set_kind("static")
    add_deps("glsl-ir")
    add_includedirs("compiler/ast-inspector", {public = true})
    add_headerfiles("compiler/ast-inspector/asi-inspector.h")
    add_files("compiler/ast-inspector/asi-inspector.cc")
    on_load(function (target)
        target:add("includedirs", target:autogendir())
    end)
    before_build(function (target)
        import("core.project.depend")
        local root = path.join(target:scriptdir(), "compiler/ast-inspector")
        local assets = {"asi-shell.html", "asi-view.css", "asi-view.js"}
        local enums = {
            {"ir-node-kind.h", "IrNodeKind", "AstiNodeName"},
            {"ir-operator-kind.h", "IrOperatorKind", "AstiOperatorName"},
            {"ir-syntax-kind.h", "IrSyntaxKind", "AstiSyntaxName"},
            {"ir-child-role.h", "IrChildRole", "AstiRoleName"},
            {"ir-semantic-kind.h", "IrBasicType", "AstiTypeName"},
        }
        local files = {path.join(target:scriptdir(), "xmake.lua")}
        for _, name in ipairs(assets) do
            table.insert(files, path.join(root, name))
        end
        for _, entry in ipairs(enums) do
            table.insert(files, path.join(root, "..", "ast", entry[1]))
        end
        local output = path.join(target:autogendir(), "asi-generated.h")
        depend.on_changed(function ()
            local lines = {}
            for index, name in ipairs({"AstiShell", "AstiStyle", "AstiScript"}) do
                local data = io.readfile(path.join(root, assets[index]))
                assert(not data:find(')ASTI"', 1, true), "Inspector asset contains its C++ raw string terminator")
                if index == 1 then
                    local previous = 0
                    for _, marker in ipairs({"@ASTI_STYLE@", "@ASTI_DATA@", "@ASTI_SCRIPT@"}) do
                        local position = assert(data:find(marker, previous + 1, true),
                                                "Missing or out of order inspector placeholder: " .. marker)
                        assert(not data:find(marker, position + 1, true), "Repeated inspector placeholder: " .. marker)
                        previous = position
                    end
                end
                table.insert(lines, 'constexpr char ' .. name .. '[] = R"ASTI(' .. data .. ')ASTI";')
            end
            for _, entry in ipairs(enums) do
                local source = io.readfile(path.join(root, "..", "ast", entry[1]))
                local body = assert(source:match("enum class " .. entry[2] .. "%s*[^\n]*{%s*(.-)};"))
                body = body:gsub("/%*.-%*/", ""):gsub("//[^\n]*", "")
                table.insert(lines, "const char* " .. entry[3] .. "(" .. entry[2] .. " value) {")
                table.insert(lines, "    switch (value) {")
                for piece in body:gmatch("[^,]+") do
                    local name = piece:match("^%s*([%w_]+)%s*$")
                    if name then
                        table.insert(lines, '    case ' .. entry[2] .. '::' .. name .. ': return "' .. name .. '";')
                    else
                        assert(not piece:match("%S"), "Unsupported inspector enum entry: " .. piece)
                    end
                end
                table.insert(lines, '    }\n    return "UNKNOWN";\n}')
            end
            io.writefile(output, table.concat(lines, "\n") .. "\n")
        end, {dependfile = path.join(target:dependir(), "asi-generated.h.d"), files = files, changed = not os.isfile(output)})
    end)

-- The command-line adapter keeps the compiler dependency out of the exporter.
target("glsl-asti")
    set_kind("binary")
    set_default(false)
    set_rundir(os.projectdir())
    add_deps("glsl-compiler", "glsl-ast-inspector")
    add_files("compiler/ast-inspector/asi-main.cc")

-- Build the same compiler for the offline editor's Web Worker.
if is_plat("wasm") then
    target("glsl-asti-wasm")
        set_kind("binary")
        set_default(false)
        set_filename("asi-compiler.js")
        add_deps("glsl-compiler", "glsl-ast-inspector")
        add_files("compiler/ast-inspector/asi-wasm.cc")
        add_ldflags("--no-entry", "-fexceptions", "-sMODULARIZE=1", "-sEXPORT_NAME=createAstiCompiler",
                    "-sENVIRONMENT=worker", "-sALLOW_MEMORY_GROWTH=1", "-sSTACK_SIZE=1048576",
                    "-sDYNAMIC_EXECUTION=0",
                    "-sEXPORTED_FUNCTIONS=_asi_compile,_asi_ast,_asi_diagnostics,_asi_semantic_error,_asi_check_link,_malloc,_free",
                    "-sEXPORTED_RUNTIME_METHODS=UTF8ToString,HEAPU8",
                    {force = true})
end

-- Keep tests out of default library builds.
local function compiler_test(name, suite, source, ...)
    target(name)
        set_kind("binary")
        set_default(false)
        add_deps(...)
        for _, file in ipairs(table.wrap(source)) do
            add_files(file)
        end
        add_tests(suite)
    target_end()
end

compiler_test("ir-tests", "nodes", ast .. "ir-test.cc", "glsl-ir")
compiler_test("ast-bundle-tests", "round-trip", ast .. "bundle/test.cc",
              "glsl-ast-bundle", "glsl-compiler")
compiler_test("opt-tests", "optimizer", "compiler/opt/opt-test.cc", "glsl-compiler")
compiler_test("program-tests", "declarations", program .. "program-test.cc",
              "glsl-program", "glsl-compiler")

local tests = "../../benchmark/glsl-compiler/"
if os.isfile(path.join(os.scriptdir(), tests, "host-test.cc")) then
    compiler_test("codegen-tests", "generation", tests .. "host-test.cc",
                  "glsl-compiler", "glsl-codegen-javascript", "glsl-codegen-cxx")
end
if os.isfile(path.join(os.scriptdir(), tests, "spirv-test.cc")) then
    local sources = {
        tests .. "spirv-test.cc", tests .. "source-test.cc",
        tests .. "semantic-test.cc", tests .. "performance-test.cc"
    }
    compiler_test("glsl-spir-v-tests", "stages", sources,
                  "glsl-compiler", "glsl-spir-v", "glsl-glsl", "glsl-hlsl", "glsl-msl",
                  "glsl-ast-bundle")
end
