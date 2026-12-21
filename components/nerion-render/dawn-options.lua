-- Optional native WebGPU SDK for nerion-render.
option("dawn_root")
    set_default("")
    set_showmenu(true)
    set_description("Optional Dawn installation prefix or source tree for native WebGPU")
option_end()

option("dawn_build")
    set_default("")
    set_showmenu(true)
    set_description("Dawn build directory with libdawn_combined and gen/include for --dawn_root")
option_end()
