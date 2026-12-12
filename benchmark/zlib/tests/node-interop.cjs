/**
 * Verifies bidirectional interoperability with the installed node:zlib module.
 * Run through benchmark/run-clean.py so the fixtures and build use temporary storage.
 */
const assert = require('node:assert/strict');
const { execFileSync } = require('node:child_process');
const fs = require('node:fs');
const path = require('node:path');
const zlib = require('node:zlib');

const directory = fs.mkdtempSync(path.join(process.env.NXR_TEST_RUN_DIR, 'node-zlib-'));
const input = Buffer.alloc(100_000);
const prefix = Buffer.from('中文 Zlib \0🌏');
prefix.copy(input);
for (let offset = prefix.length; offset < input.length; ++offset) {
    input[offset] = ((offset * 11) ^ (offset >>> 4)) & 255;
}

const formats = [
    ['deflate', zlib.deflateSync, zlib.inflateSync],
    ['raw', zlib.deflateRawSync, zlib.inflateRawSync],
    ['gzip', zlib.gzipSync, zlib.gunzipSync],
    ['brotli', zlib.brotliCompressSync, zlib.brotliDecompressSync],
    ['zstd', zlib.zstdCompressSync, zlib.zstdDecompressSync],
];

try {
    fs.writeFileSync(path.join(directory, 'input'), input);
    for (const [format, compress] of formats) {
        fs.writeFileSync(path.join(directory, format + '.node'), compress(input));
    }
    execFileSync('xmake', ['build', 'zlib_tests'], { stdio: 'inherit' });
    execFileSync('xmake', ['run', 'zlib_tests', directory], { stdio: 'inherit', timeout: 30_000 });
    for (const [format, , decompress] of formats) {
        for (const suffix of ['.cpp', '.fast']) {
            assert.deepEqual(decompress(fs.readFileSync(path.join(directory, format + suffix))), input, format);
        }
    }
    console.log(`Bidirectional node:zlib interoperability passed (${process.version}).`);
} finally {
    fs.rmSync(directory, { recursive: true, force: true });
}
