target("request-animation-frame")
    add_files("../macos/backend.mm", {mxxflags = "-fobjc-arc"})
    add_frameworks("AppKit", "CoreVideo", "QuartzCore", {public = true})
target_end()
