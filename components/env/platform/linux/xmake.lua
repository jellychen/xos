target("env")
    add_files("../portable/environment.cc")
    add_defines("XOS_ENV_HAS_ENVIRON")
target_end()
