target("request-animation-frame")
    add_files("backend.cc")
    add_syslinks("dl", {public = true})
target_end()
