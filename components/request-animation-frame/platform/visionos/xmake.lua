target("request-animation-frame")
    add_files("../visionos/backend.mm", {mxxflags = "-fobjc-arc"})
    add_frameworks("UIKit", "QuartzCore", {public = true})
target_end()
