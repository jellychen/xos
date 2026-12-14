target("request-animation-frame")
    add_files("../android/backend.cc")
    add_syslinks("android", {public = true})
target_end()
