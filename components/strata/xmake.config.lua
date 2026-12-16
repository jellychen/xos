-- Boolean build defaults shared by standalone and repository builds.
-- Override any entry with xmake f --strata_<name>=y/n for a single build.
STRATA_MODULES = {
    metadata      = true,  -- Checksummed LOG metadata and recovery
    sqlite        = false, -- Optional SQLite B-tree backend for existing volumes
    history       = true, -- Workspace snapshots, historical reads and complete rollback
    simd          = true,  -- Master switch for explicit Strata CPU optimizations
    neon          = true,  -- AArch64 byte scans and compression sampling
    sse2          = true,  -- x86-64 baseline byte scans and compression sampling
    avx2          = true,  -- x86-64 runtime-dispatched wide byte scans
    crc32         = true,  -- ARM CRC or x86 SSE4.2 CRC32C when available
    compression   = true,  -- Adaptive lossless compression
    zstd          = true,  -- Zstandard for new packed LOG volumes
    deduplication = true, -- Exact sharing across unrelated files
    cache         = true, -- Bounded in-process file cache
    search        = true, -- Persistent trigram index and basename search
    protection    = true, -- Protected files, requires an OpenSSL SDK and a KeyStore
    mount         = true, -- Native mount adapters, subject to host driver availability
    tests         = true, -- Correctness and recovery tests
    perf          = true, -- Write-back and native comparison benchmarks
}
