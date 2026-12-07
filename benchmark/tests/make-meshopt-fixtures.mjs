/**
 * @file make-meshopt-fixtures.mjs
 * @brief Generates a small independently decoded reference for both glTF meshopt extensions.
 */

import { writeFile } from "node:fs/promises";
import { join, resolve } from "node:path";
import { pathToFileURL } from "node:url";

const [encoderFile, decoderFile, output] = process.argv.slice(2);
if (!output) {
    throw new Error("Supply the meshoptimizer v1.0 encoder, r187 decoder, and output directory");
}
const { MeshoptEncoder } = await import(pathToFileURL(resolve(encoderFile)).href);
const { MeshoptDecoder } = await import(pathToFileURL(resolve(decoderFile)).href);
await Promise.all([MeshoptEncoder.ready, MeshoptDecoder.ready]);

const streams = [];
const accessors = [];

/**
 * @brief Register a stream and produce independent reference bytes using Three.js's decoder.
 * @return Buffer-view ordinal shared by all three files.
 */
function AddStream(values, stride, mode = "ATTRIBUTES", filter = "NONE", vertex = false) {
    const bytes = new Uint8Array(values.buffer, values.byteOffset, values.byteLength);
    const count = bytes.length / stride;
    const modern = MeshoptEncoder.encodeGltfBuffer(bytes, count, stride, mode, 1);
    const decoded = new Uint8Array(bytes.length);
    MeshoptDecoder.decodeGltfBuffer(decoded, count, stride, modern, mode, filter);
    // EXT predates YCoCg and vertex codec version 1. Preserve exactly the same RGBA bytes.
    const legacy = MeshoptEncoder.encodeGltfBuffer(
        filter === "COLOR" ? decoded : bytes, count, stride, mode, 0);
    return streams.push({ decoded, modern, legacy, mode, filter, count, stride, vertex }) - 1;
}

/** @brief Append a typed access view onto one of the fixture's shared streams. */
function AddAccessor(bufferView, type, componentType, count, extra = {}) {
    return accessors.push({ bufferView, type, componentType, count, ...extra }) - 1;
}

const points = new Float32Array([
    -0.77, -0.59, 0, 123, 0.79, -0.58, 0, 456, -0.78, 0.61, 0, 789, 0.80, 0.60, 0, 321,
]);
const sparsePositions = new Float32Array([0.74, -0.5, 0, 0.62, 0.71, 0]);
const sparseOffsets = AddStream(new Uint16Array([1, 3]), 2, "INDICES");
const sparseValues = AddStream(sparsePositions, 12);
const position = AddAccessor(AddStream(points, 16, "ATTRIBUTES", "NONE", true), "VEC3", 5126, 4, {
    min: [-0.78, -0.59, 0], max: [0.74, 0.71, 0],
    sparse: { count: 2, indices: { bufferView: sparseOffsets, componentType: 5123 },
        values: { bufferView: sparseValues } },
});
const normal = AddAccessor(AddStream(MeshoptEncoder.encodeFilterOct(
    new Float32Array([0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1]), 4, 8, 12),
    8, "ATTRIBUTES", "OCTAHEDRAL", true), "VEC3", 5122, 4, { normalized: true });
const colors = AddAccessor(AddStream(MeshoptEncoder.encodeFilterColor(
    new Float32Array([0.12, 0.32, 0.54, 1, 0.66, 0.24, 0.14, 1,
        0.12, 0.71, 0.38, 1, 0.68, 0.53, 0.25, 1]), 4, 4, 8),
    4, "ATTRIBUTES", "COLOR", true), "VEC4", 5121, 4, { normalized: true });
const joints = AddAccessor(AddStream(new Uint8Array(16), 4, "ATTRIBUTES", "NONE", true),
    "VEC4", 5121, 4);
const weights = AddAccessor(AddStream(new Uint8Array([255, 0, 0, 0, 255, 0, 0, 0,
    255, 0, 0, 0, 255, 0, 0, 0]), 4, "ATTRIBUTES", "NONE", true),
    "VEC4", 5121, 4, { normalized: true });
const tri = AddAccessor(AddStream(new Uint16Array([0, 1, 2, 2, 1, 3]), 2, "TRIANGLES"),
    "SCALAR", 5123, 6);
const sequence = AddAccessor(AddStream(new Uint32Array([0, 1, 2, 2, 1, 3]), 4, "INDICES"),
    "SCALAR", 5125, 6);
const morph = AddAccessor(AddStream(new Float32Array([0, 0, 0, 0.18, 0.07, 0,
    0.02, 0.21, 0, 0.17, 0.37, 0]), 12, "ATTRIBUTES", "NONE", true), "VEC3", 5126, 4,
    { min: [0, 0, 0], max: [0.18, 0.37, 0] });
const time = AddAccessor(AddStream(new Float32Array([0, 1]), 4), "SCALAR", 5126, 2,
    { min: [0], max: [1] });
const translations = AddAccessor(AddStream(MeshoptEncoder.encodeFilterExp(
    new Float32Array([0, 0, 0, 0.23, -0.12, 0]), 2, 12, 19, "SharedComponent"),
    12, "ATTRIBUTES", "EXPONENTIAL"), "VEC3", 5126, 2);
const rotations = AddAccessor(AddStream(MeshoptEncoder.encodeFilterQuat(
    new Float32Array([0, 0, 0, 1, 0, 0, Math.sin(0.24), Math.cos(0.24)]), 2, 8, 15),
    8, "ATTRIBUTES", "QUATERNION"), "VEC4", 5122, 2, { normalized: true });
const influences = AddAccessor(AddStream(new Float32Array([0, 1]), 4), "SCALAR", 5126, 2);
const bind = AddAccessor(AddStream(new Float32Array([
    1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1,
]), 64), "MAT4", 5126, 1);

const model = {
    asset: { version: "2.0", generator: "NXR meshopt regression fixture" },
    extensionsUsed: ["KHR_mesh_quantization"],
    extensionsRequired: ["KHR_mesh_quantization"],
    scene: 0,
    scenes: [{ nodes: [0, 1, 2] }],
    nodes: [{ name: "Fold", mesh: 0, skin: 0 }, { name: "Joint" },
        { name: "Static", mesh: 1, translation: [1.15, -0.2, -0.35], scale: [0.45, 0.45, 1] }],
    skins: [{ joints: [1], inverseBindMatrices: bind }],
    meshes: [
        { weights: [0], extras: { targetNames: ["FoldUp"] },
            primitives: [{ indices: tri, material: 0, targets: [{ POSITION: morph }],
                attributes: { POSITION: position, NORMAL: normal, COLOR_0: colors,
                    JOINTS_0: joints, WEIGHTS_0: weights } }] },
        { primitives: [{ indices: sequence, material: 0,
            attributes: { POSITION: position, NORMAL: normal, COLOR_0: colors } }] },
    ],
    materials: [{ pbrMetallicRoughness: { metallicFactor: 0, roughnessFactor: 0.78 } }],
    animations: [{ name: "Lift", samplers: [translations, rotations, influences].map(
        output => ({ input: time, output, interpolation: "LINEAR" })),
    channels: ["translation", "rotation", "weights"].map((path, sampler) =>
        ({ sampler, target: { node: path === "weights" ? 0 : 1, path } })) }],
    accessors,
};

/**
 * @brief Pack the reference or compressed streams with the same accessor layout.
 * @return glTF JSON and its corresponding embedded buffer bytes.
 */
function Pack(extension) {
    const document = structuredClone(model);
    const chunks = [];
    let bytes = 0;
    let placeholder = 0;
    document.bufferViews = streams.map(stream => {
        const { decoded, legacy, modern, mode, filter, count, stride, vertex } = stream;
        const payload = extension === "EXT_meshopt_compression" ? legacy : extension ? modern : decoded;
        const view = { buffer: extension ? 1 : 0, byteOffset: extension ? placeholder : bytes,
            byteLength: decoded.length, ...(vertex ? { byteStride: stride, target: 34962 } : {}) };
        if (extension) {
            const preset = extension === "EXT_meshopt_compression" && filter === "COLOR" ? "NONE" : filter;
            view.extensions = { [extension]: {
                buffer: 0, byteOffset: bytes, byteLength: payload.length, byteStride: stride,
                count, mode, filter: preset,
            } };
            placeholder += (decoded.length + 3) & ~3;
        }
        const padding = Buffer.alloc((-payload.length) & 3);
        chunks.push(Buffer.from(payload), padding);
        bytes += payload.length + padding.length;
        return view;
    });
    document.buffers = [{ byteLength: bytes }];
    if (extension) {
        document.extensionsUsed.push(extension);
        document.extensionsRequired.push(extension);
        document.buffers.push({ byteLength: placeholder, extensions: { [extension]: { fallback: true } } });
    }
    return { document, body: Buffer.concat(chunks) };
}

/** @brief Write a glTF JSON file with its complete compressed BIN payload embedded as a URI. */
async function SaveText(name, extension) {
    const { document, body } = Pack(extension);
    document.buffers[0].uri = "data:application/octet-stream;base64," + body.toString("base64");
    await writeFile(join(output, name), JSON.stringify(document, null, 2) + "\n");
}

/** @brief Write a valid GLB containing its JSON and aligned BIN chunks. */
async function SaveBinary(name, extension) {
    const { document, body } = Pack(extension);
    const source = Buffer.from(JSON.stringify(document));
    const json = Buffer.concat([source, Buffer.alloc((-source.length) & 3, 32)]);
    const header = Buffer.alloc(20);
    header.write("glTF");
    header.writeUInt32LE(2, 4);
    header.writeUInt32LE(28 + json.length + body.length, 8);
    header.writeUInt32LE(json.length, 12);
    header.write("JSON", 16);
    const bin = Buffer.alloc(8);
    bin.writeUInt32LE(body.length);
    bin.write("BIN\0", 4);
    await writeFile(join(output, name), Buffer.concat([header, json, bin, body]));
}

await SaveBinary("meshopt-reference.glb");
await SaveText("meshopt-ext.gltf", "EXT_meshopt_compression");
await SaveBinary("meshopt-khr.glb", "KHR_meshopt_compression");

// Keep the index data itself valid meshopt. The decoder must reject its decoded sparse offset.
streams[sparseOffsets].modern = MeshoptEncoder.encodeIndexSequence(
    new Uint16Array([1, 9]), 2, 2);
await SaveBinary("meshopt-invalid-sparse.glb", "KHR_meshopt_compression");
