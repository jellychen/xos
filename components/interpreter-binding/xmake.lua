target("interpreter_binding")
    set_kind("static")
    set_exceptions("cxx")
    add_deps("interpreter", {public = true})
    add_headerfiles("(interpreter-binding.h)", "(console/console.h)", "(performance/performance.h)",
                    {prefixdir = "components/interpreter-binding"})
    add_files("interpreter-binding.cc", "console/console.cc", "performance/performance.cc")
target_end()
