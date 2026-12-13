if XOS_CRYPTO_NATIVE and CRYPTO_ALGORITHMS.hash and CRYPTO_ALGORITHMS.signature then
    target("seal-tests")
        set_kind("binary")
        set_default(false)
        set_languages("cxx20")
        set_exceptions("cxx")
        add_deps("seal")
        add_files("seal-tests.cc")
        add_tests("seal", {timeout = 60})
    target_end()
end
