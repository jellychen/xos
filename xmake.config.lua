-- Set a component to false to exclude it and its benchmarks from the root build.
-- Platform and SDK requirements still apply when a component is enabled.
XOS_COMPONENTS = {
    asm                       = true,
    audio                     = true,
    av                        = true,
    barcode                   = true,
    ["barcode-creator"]       = true,
    capture                   = true,
    clipboard                 = true,
    common                    = true,
    comet                     = true,
    crypto                    = true,
    seal                      = true,
    dll                       = true,
    ["flexbox-layouter"]      = true,
    ["gl-context"]            = true,
    ["glsl-compiler"]         = true,
    hooker                    = true,
    ["include-blob"]           = true,
    ini                       = true,
    interpreter               = true,
    ["interpreter-binding"]   = true,
    ["interpreter-inspector"] = true,
    io                        = true,
    ["io-bluetooth"]          = true,
    ipc                       = true,
    lanhello                  = true,
    ["link-probe"]            = true,
    location                  = true,
    memberlist                = true,
    mimalloc                  = true,
    minios                    = true,
    nerion                    = true,
    net                       = true,
    ["net-icmp-tracer"]       = true,
    ["net-p2p"]               = true,
    ["net-proxy"]             = true,
    onnx                      = true,
    os                        = true,
    picasso                   = true,
    platform                  = true,
    ["printer-slicer"]        = true,
    rof                       = true,
    rtc                       = true,
    sensors                   = true,
    service                   = true,
    store                     = true,
    ["store-db"]              = true,
    memora                    = true,
    subscriber                = true,
    toml                      = true,
    torrent                   = true,
    ui                        = true,
    usb                       = true,
    val                       = true,
    xcom                      = true,
    zlib                      = true,
}

-- Compile one GL state profile. An explicit --gl_context_profile overrides this value.
-- OpenGL: gl10..gl15, gl20, gl21, gl30..gl33, gl40..gl46
-- OpenGL ES: gles11, gles20, gles30, gles31, gles32
XOS_GL_CONTEXT_PROFILE = "gl33"

-- Memora: "single" for a threadless heap, "multi" for a shared heap with background GC.
-- "auto" selects "single" on Wasm, WASI and Emscripten. --memora_single_thread=y/n overrides it.
XOS_MEMORA_THREAD_MODE = "auto"
