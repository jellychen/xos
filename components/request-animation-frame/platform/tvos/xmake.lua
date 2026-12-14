target("request-animation-frame")
    add_files("../ios/backend.mm", {mxxflags = "-fobjc-arc"})
    add_frameworks("UIKit", "QuartzCore", {public = true})
target_end()
