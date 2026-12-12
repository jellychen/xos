if not XOS_CRYPTO_NATIVE then
    target("crypto_tests")
        set_kind("binary")
        set_default(false)
        set_exceptions("no-cxx")
        add_deps("crypto")
        add_files("unsupported-tests.cc")
        if XOS_CRYPTO_SYSTEM == "emscripten" then
            set_filename("crypto_tests.js")
        elseif XOS_CRYPTO_SYSTEM == "wasi" then
            set_filename("crypto_tests.wasm")
        else
            add_tests("unsupported", {timeout = 10})
        end
    target_end()
    return
end

target("crypto_tests")
    set_kind("binary")
    set_default(false)
    set_exceptions("cxx")
    add_deps("crypto")
    add_files("crypto-tests.cc")
    add_tests("crypto", {timeout = 60})
    if is_plat("macosx", "windows", "linux") and is_plat(os.host()) then
        add_tests("no_provider", {timeout = 10, runargs = {"--no-provider"},
            runenvs = {OPENSSL_CONF = path.join(os.scriptdir(), "null-provider.cnf")}})
    end
target_end()

target("crypto_provider_tests")
    set_kind("binary")
    set_default(false)
    set_exceptions("cxx")
    add_deps("crypto")
    add_files("crypto-provider-tests.cc")
    add_tests("catalog", {timeout = 90})
target_end()

target("crypto_bench")
    set_kind("binary")
    set_default(false)
    set_exceptions("cxx")
    add_deps("crypto")
    add_files("crypto-bench.cc")
target_end()
