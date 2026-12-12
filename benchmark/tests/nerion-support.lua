-- The same SDK consumer also runs in builds without a graphics SDK or a window server.
target("nerion_support_tests")
    add_rules("xos.nerion.dependencies")
    set_kind("binary")
    set_default(false)
    add_deps("nerion")
    add_files("nerion-support.cc")
    if XOS_NERION_SUPPORT_ONLY then
        add_defines("NXR_EXPECT_NO_RASTER", "NXR_EXPECT_TRACE=0")
    end
    add_tests("nerion-support")
target_end()
