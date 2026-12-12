-- Switch individual wire formats on or off. Enabled formats still require a
-- compatible target SDK. Disabled formats report unsupported through the same API.
ZLIB_ALGORITHMS = {
    gzip        = true, -- gzip members
    zlib        = true, -- zlib-wrapped DEFLATE (also used by ROF)
    deflate_raw = true, -- raw DEFLATE
    brotli      = true,
    zstd        = true,
    lz4         = true, -- LZ4 frame with optional content size
    lz4_block   = true, -- raw LZ4 block, no private size prefix
    snappy      = true, -- raw Snappy block with varint length
    lzf         = true, -- raw LZF block, built in
    libdeflate  = true, -- optional accelerator for CompressFast on DEFLATE formats
}
