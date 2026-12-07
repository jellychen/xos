/**
 * @file make-ktx2-fixture.mjs
 * @brief Generate a material and mip sampling fixture from two pinned Three.js test images.
 */

import { createHash } from "node:crypto";
import { readFile, writeFile } from "node:fs/promises";
import { join } from "node:path";
import { zstdCompressSync } from "node:zlib";

const [, , input, output] = process.argv;
if (!input || !output) {
    throw new Error("Usage: node benchmark/tests/make-ktx2-fixture.mjs THREE_KTX2_DIRECTORY OUTPUT.gltf");
}

/** Read one exact upstream r187 test asset before embedding its bytes. */
async function Pinned(name, hash) {
    const data = await readFile(join(input, name));
    if (createHash("sha256").update(data).digest("hex") !== hash) {
        throw new Error(`Expected the Three.js r187 ${name} texture`);
    }
    return data;
}

/** Encode the same UASTC blocks with per-level Zstandard, including the small non-square tails. */
function Supercompress(source) {
    const count = source.readUInt32LE(40);
    const index = 80;
    const end = source.readUInt32LE(56) + source.readUInt32LE(60);
    const header = Buffer.from(source.subarray(0, end));
    header.writeUInt32LE(2, 44);
    const chunks = [header];
    let offset = header.length;
    // KTX2 places smallest levels first in the binary payload, while the index is base first.
    for (let level = count - 1; level >= 0; --level) {
        const entry = index + level * 24;
        const first = Number(source.readBigUInt64LE(entry));
        const size = Number(source.readBigUInt64LE(entry + 8));
        const compressed = zstdCompressSync(source.subarray(first, first + size));
        header.writeBigUInt64LE(BigInt(offset), entry);
        header.writeBigUInt64LE(BigInt(compressed.length), entry + 8);
        header.writeBigUInt64LE(BigInt(size), entry + 16);
        chunks.push(compressed);
        offset += compressed.length;
    }
    return Buffer.concat(chunks);
}

const etc1s = await Pinned("2d_etc1s.ktx2",
    "e56ddcc757fc73ff06bb0dac2a3533ce79c1e196ad895a3ff7dcc4d9de6b9d5d");
const uastc = await Pinned("2d_uastc.ktx2",
    "21b6912cae1f074ae3eda1b751f43c36eafc7eb83f3af71f85bba2ccbafce125");
const fallback = await readFile(new URL("./assets/texture-rgba.png", import.meta.url));
const uri = (type, data) => `data:${type};base64,${data.toString("base64")}`;

// Share the quad's positions and UVs across every card. UV zero is at the top-left of the image.
const vertices = Buffer.alloc(120);
const attributes = [0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0,
    0, 1, 1, 1, 1, 0, 0, 0];
attributes.forEach((value, index) => vertices.writeFloatLE(value, index * 4));
Buffer.from([0, 1, 2, 0, 2, 3]).copy(vertices, 80);
const gltf = {
    asset: { version: "2.0", generator: "NXR KTX2 parity fixture" },
    extensionsUsed: ["KHR_texture_basisu", "KHR_materials_unlit", "KHR_texture_transform"],
    scene: 0,
    scenes: [{ nodes: [0, 1, 2, 3, 4, 5] }],
    buffers: [{ byteLength: vertices.length, uri: uri("application/octet-stream", vertices) }],
    bufferViews: [
        { buffer: 0, byteOffset: 0, byteLength: 48, target: 34962 },
        { buffer: 0, byteOffset: 48, byteLength: 32, target: 34962 },
        { buffer: 0, byteOffset: 80, byteLength: 6, target: 34963 },
    ],
    accessors: [
        { bufferView: 0, componentType: 5126, count: 4, type: "VEC3", min: [0, 0, 0], max: [1, 1, 0] },
        { bufferView: 1, componentType: 5126, count: 4, type: "VEC2" },
        { bufferView: 2, componentType: 5121, count: 6, type: "SCALAR" },
    ],
    images: [{ uri: uri("image/png", fallback) },
        ...[etc1s, uastc, Supercompress(uastc)].map(data => ({ uri: uri("image/ktx2", data) }))],
    textures: [1, 2, 3].map(source => ({ source: 0, sampler: 0,
        extensions: { KHR_texture_basisu: { source } } })),
    samplers: [{ magFilter: 9729, minFilter: 9985, wrapS: 10497, wrapT: 10497 }],
    nodes: [], meshes: [], materials: [],
};

for (let index = 0; index < 6; ++index) {
    const column = index % 3;
    const minified = index >= 3;
    const coordinates = minified ? { scale: [5, 5], offset: [0.016, 0.021] } : undefined;
    gltf.nodes.push({ name: `${minified ? "Mip" : "Base"}${column}`, mesh: index,
        translation: [column * 64 + 2, minified ? 3 : 67, 0], scale: [60, 58, 1] });
    gltf.meshes.push({ primitives: [{ attributes: { POSITION: 0, TEXCOORD_0: 1 },
        indices: 2, material: index }] });
    gltf.materials.push({
        extensions: { KHR_materials_unlit: {} }, alphaMode: "BLEND",
        pbrMetallicRoughness: { baseColorTexture: { index: column,
            extensions: coordinates ? { KHR_texture_transform: coordinates } : undefined } },
    });
}
await writeFile(output, `${JSON.stringify(gltf, null, 2)}\n`);
