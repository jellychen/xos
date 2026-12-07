/**
 * Prepare the pinned Three.js Face Cap sample for the native glTF loader.
 * Run with the local Three.js r187 package, the upstream GLB and the output path.
 */

import { createHash } from 'node:crypto';
import { mkdir, readFile, writeFile } from 'node:fs/promises';
import { createRequire } from 'node:module';
import { dirname, resolve } from 'node:path';
import { pathToFileURL } from 'node:url';
import { compileFunction } from 'node:vm';
import { crc32, deflateSync } from 'node:zlib';

/** Build a PNG chunk including the checksum over its type and payload. */
function PngChunk(type, payload) {
    const chunk = Buffer.alloc(12 + payload.length);
    chunk.writeUInt32BE(payload.length);
    chunk.write(type, 4, 'ascii');
    payload.copy(chunk, 8);
    chunk.writeUInt32BE(crc32(chunk.subarray(4, -4)), chunk.length - 4);
    return chunk;
}

/** Encode RGBA8 pixels in the original glTF texture row order. */
function EncodePng(width, height, pixels) {
    const header = Buffer.alloc(13);
    header.writeUInt32BE(width, 0);
    header.writeUInt32BE(height, 4);
    header[8] = 8;
    header[9] = 6;
    const rowBytes = width * 4;
    const rows = Buffer.alloc((rowBytes + 1) * height);
    for (let row = 0; row < height; ++row) {
        rows.set(pixels.subarray(row * rowBytes, (row + 1) * rowBytes),
                 row * (rowBytes + 1) + 1);
    }
    return Buffer.concat([
        Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]),
        PngChunk('IHDR', header),
        PngChunk('IDAT', deflateSync(rows)),
        PngChunk('IEND', Buffer.alloc(0))
    ]);
}

/** Load the CommonJS Basis transcoder bundled with the local Three.js package. */
async function LoadBasis(libs) {
    const filename = resolve(libs, 'basis/basis_transcoder.js');
    const wasmBinary = await readFile(resolve(libs, 'basis/basis_transcoder.wasm'));
    const exported = { exports: {} };
    const load = compileFunction(await readFile(filename, 'utf8'),
        ['module', 'exports', 'require', '__dirname', '__filename'], { filename });
    load(exported, exported.exports, createRequire(filename), dirname(filename), filename);
    const basis = await exported.exports({ wasmBinary });
    basis.initializeBasis();
    return basis;
}

/** Decode the sample's 2D texture to a PNG. The renderer generates its mip levels. */
function DecodeTexture(bytes, basis) {
    const texture = new basis.KTX2File(new Uint8Array(bytes));
    try {
        const rgba32 = 13;
        const width = texture.getWidth();
        const height = texture.getHeight();
        if (!width || !height || !texture.startTranscoding()) {
            throw new Error('Cannot start the Face Cap Basis texture transcoder');
        }
        const pixels = new Uint8Array(
            texture.getImageTranscodedSizeInBytes(0, 0, 0, rgba32));
        if (!texture.transcodeImage(pixels, 0, 0, 0, rgba32, 0, -1, -1)) {
            throw new Error('Cannot transcode the Face Cap texture to RGBA8');
        }
        return EncodePng(width, height, pixels);
    } finally {
        texture.close();
        texture.delete();
    }
}

/** Encode a GLB chunk with the required alignment and padding value. */
function GlbChunk(type, payload, padding = 0) {
    const length = Math.ceil(payload.length / 4) * 4;
    const chunk = Buffer.alloc(8 + length, padding);
    chunk.writeUInt32LE(length, 0);
    chunk.write(type, 4, 'ascii');
    payload.copy(chunk, 8);
    return chunk;
}

/** Bake the sample's shared base-color UV scale and offset into float vertex attributes. */
function BakeTextureCoordinates(gltf, views, append) {
    const texture = gltf.materials[0].pbrMetallicRoughness.baseColorTexture;
    const { scale, offset } = texture.extensions.KHR_texture_transform;
    const baked = new Set();
    for (const mesh of gltf.meshes) {
        for (const primitive of mesh.primitives) {
            const index = primitive.attributes.TEXCOORD_0;
            if (baked.has(index)) {
                continue;
            }
            baked.add(index);
            const accessor = gltf.accessors[index];
            const source = views[accessor.bufferView];
            const stride = gltf.bufferViews[accessor.bufferView].byteStride ?? 4;
            const uv = Buffer.alloc(accessor.count * 8);
            for (let i = 0; i < accessor.count; ++i) {
                const entry = (accessor.byteOffset ?? 0) + i * stride;
                uv.writeFloatLE(source.readUInt16LE(entry) * scale[0] + offset[0], i * 8);
                uv.writeFloatLE(source.readUInt16LE(entry + 2) * scale[1] + offset[1], i * 8 + 4);
            }
            const bufferView = gltf.bufferViews.length;
            gltf.bufferViews.push({ ...append(uv), target: 34962 });
            Object.assign(accessor, { bufferView, byteOffset: 0, componentType: 5126 });
        }
    }
    delete texture.extensions.KHR_texture_transform;
    if (Object.keys(texture.extensions).length === 0) {
        delete texture.extensions;
    }
}

/** Prepare the PNG texture and UVs while preserving the original compressed geometry and clips. */
async function Prepare(three, source, destination, expandMeshopt) {
    const input = await readFile(source);
    const hash = createHash('sha256').update(input).digest('hex');
    if (hash !== '6bfce6d0fcbb5839f5102b79733007859fef7c5df6d9eb49e2264542810b5f64') {
        throw new Error('Expected the Face Cap GLB from Three.js r187');
    }

    const libs = resolve(three, 'examples/jsm/libs');
    const { MeshoptDecoder } = await import(pathToFileURL(resolve(libs, 'meshopt_decoder.module.js')));
    await MeshoptDecoder.ready;
    const basis = await LoadBasis(libs);
    const jsonEnd = 20 + input.readUInt32LE(12);
    const gltf = JSON.parse(input.toString('utf8', 20, jsonEnd));
    const binary = input.subarray(jsonEnd + 8);
    const ktxViews = new Set(gltf.images.map(image => image.bufferView));
    const uvViews = new Set(gltf.meshes.flatMap(mesh => mesh.primitives.map(primitive =>
        gltf.accessors[primitive.attributes.TEXCOORD_0].bufferView)));
    const chunks = [];
    const views = [];
    let byteLength = 0;
    const append = bytes => {
        const padding = (4 - byteLength % 4) % 4;
        chunks.push(Buffer.alloc(padding), bytes);
        byteLength += padding;
        const view = { buffer: 0, byteOffset: byteLength, byteLength: bytes.length };
        byteLength += bytes.length;
        return view;
    };

    // Keep each buffer view index stable so accessor strides and animation tracks can be reused.
    for (const [index, view] of gltf.bufferViews.entries()) {
        const compressed = view.extensions?.EXT_meshopt_compression;
        let bytes;
        if (compressed) {
            const packed = new Uint8Array(
                binary.buffer, binary.byteOffset + compressed.byteOffset, compressed.byteLength);
            // Only the texture-coordinate baker needs decoded attributes in the compressed path.
            if (expandMeshopt || uvViews.has(index)) {
                bytes = Buffer.alloc(compressed.count * compressed.byteStride);
                MeshoptDecoder.decodeGltfBuffer(
                    bytes, compressed.count, compressed.byteStride, packed,
                    compressed.mode, compressed.filter);
            }
            if (!expandMeshopt) {
                Object.assign(compressed, append(packed));
                views.push(bytes);
                continue;
            }
            delete view.extensions.EXT_meshopt_compression;
            if (Object.keys(view.extensions).length === 0) {
                delete view.extensions;
            }
        } else {
            const offset = view.byteOffset ?? 0;
            bytes = binary.subarray(offset, offset + view.byteLength);
        }
        if (ktxViews.has(index)) {
            bytes = DecodeTexture(bytes, basis);
        }
        views.push(bytes);
        Object.assign(view, append(bytes));
    }
    BakeTextureCoordinates(gltf, views, append);
    for (const image of gltf.images) {
        image.mimeType = 'image/png';
    }
    for (const texture of gltf.textures) {
        texture.source = texture.extensions.KHR_texture_basisu.source;
        delete texture.extensions.KHR_texture_basisu;
        if (Object.keys(texture.extensions).length === 0) {
            delete texture.extensions;
        }
    }
    const removed = new Set(['KHR_texture_basisu', 'KHR_texture_transform']);
    if (expandMeshopt) removed.add('EXT_meshopt_compression');
    gltf.extensionsUsed = gltf.extensionsUsed.filter(extension => !removed.has(extension));
    gltf.extensionsRequired = gltf.extensionsRequired.filter(extension => !removed.has(extension));
    gltf.buffers = expandMeshopt ? [{ byteLength }] : [{ byteLength }, gltf.buffers[1]];

    const json = GlbChunk('JSON', Buffer.from(JSON.stringify(gltf)), 0x20);
    const bin = GlbChunk('BIN\0', Buffer.concat(chunks));
    const header = Buffer.alloc(12);
    header.write('glTF');
    header.writeUInt32LE(2, 4);
    header.writeUInt32LE(header.length + json.length + bin.length, 8);
    await mkdir(dirname(destination), { recursive: true });
    await writeFile(destination, Buffer.concat([header, json, bin]));
}

const [three, source, destination, flag] = process.argv.slice(2);
if (!three || !source || !destination || (flag !== undefined && flag !== '--expand-meshopt')) {
    throw new Error('Usage: node prepare-facecap.mjs <three-r187-directory> <input.glb> <output.glb> [--expand-meshopt]');
}
await Prepare(three, source, destination, flag === '--expand-meshopt');
