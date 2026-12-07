/**
 * @file make-draco-fixture.mjs
 * @brief Generate matched animated glTF fixtures with Google Draco's upstream Node tools.
 */

import assert from "node:assert/strict";
import { writeFile } from "node:fs/promises";
import { createRequire } from "node:module";
import { resolve } from "node:path";

const require = createRequire(import.meta.url);
const [, , dracoModule] = process.argv;
if (!dracoModule) {
    throw new Error("Usage: node benchmark/tests/make-draco-fixture.mjs /path/to/draco3dgltf.js");
}
const { createEncoderModule, createDecoderModule } = require(resolve(dracoModule));
const [encode, decode] = await Promise.all([createEncoderModule({}), createDecoderModule({})]);
const builder = new encode.MeshBuilder();
const encoder = new encode.Encoder();
const input = new encode.Mesh();
const output = new encode.DracoInt8Array();
const positions = [-0.62, -0.5, 0, 0, -0.5, 0, 0.62, -0.5, 0,
    -0.62, 0.5, 0, 0, 0.5, 0, 0.62, 0.5, 0];
const faces = [0, 1, 3, 3, 1, 4, 1, 2, 4, 4, 2, 5];
const normals = Array.from({ length: 6 }, () => [0, 0, 1]).flat();
const primaryUv = [0, 1, 0.5, 1, 1, 1, 0, 0, 0.5, 0, 1, 0];
const colors = [228, 44, 32, 255, 222, 161, 48, 255, 36, 181, 104, 255,
    165, 68, 193, 255, 45, 112, 226, 255, 52, 220, 224, 255];
const selectJoint = [0, 1, 1, 0, 1, 1];
const joints = selectJoint.flatMap(index => [index, 0, 0, 0]);
const weights = selectJoint.flatMap(() => [255, 0, 0, 0]);
const specs = [
    ["POSITION", "Float", encode.POSITION, 3, positions, 5126, false],
    ["NORMAL", "Float", encode.NORMAL, 3, normals, 5126, false],
    ["TEXCOORD_0", "Float", encode.TEX_COORD, 2, primaryUv, 5126, false],
    ["COLOR_0", "UInt8", encode.COLOR, 4, colors, 5121, true],
    ["JOINTS_0", "UInt8", encode.GENERIC, 4, joints, 5121, false],
    ["WEIGHTS_0", "UInt8", encode.GENERIC, 4, weights, 5121, true],
];

assert(builder.AddFacesToMesh(input, faces.length / 3, new Int32Array(faces)));
// Keep the Draco IDs outside the glTF accessor array. The two ID spaces are independent.
for (let i = 0; i < 18; ++i) {
    assert(builder.AddUInt8Attribute(input, encode.GENERIC, 6, 1,
        new Uint8Array(6).fill(i)) >= 0);
}
const ids = {};
for (const [name, type, semantic, width, data, , normalized] of specs) {
    const values = type === "Float" ? new Float32Array(data) : new Uint8Array(data);
    const id = builder["Add" + type + "Attribute"](input, semantic, 6, width, values);
    assert(id >= 18);
    ids[name] = id;
    assert(builder.SetNormalizedFlagForAttribute(input, id, normalized));
}
encoder.SetSpeedOptions(5, 5);
encoder.SetEncodingMethod(encode.MESH_EDGEBREAKER_ENCODING);
encoder.SetAttributeQuantization(encode.POSITION, 13);
encoder.SetAttributeQuantization(encode.NORMAL, 8);
encoder.SetAttributeQuantization(encode.TEX_COORD, 12);
const size = encoder.EncodeMeshToDracoBuffer(input, output);
assert(size > 0);
const compressed = Buffer.from(Array.from({ length: size }, (_, i) => output.GetValue(i)));
for (const value of [output, input, encoder, builder]) encode.destroy(value);

// Derive the uncompressed fallback and independent streams in Draco's decoded point order.
const decoder = new decode.Decoder();
const mesh = new decode.Mesh();
const status = decoder.DecodeArrayToMesh(new Int8Array(compressed), compressed.length, mesh);
assert(status.ok());
assert.equal(mesh.num_points(), 6);
const attrs = {};
for (const [name, type, , , , component, normalized] of specs) {
    const attribute = decoder.GetAttributeByUniqueId(mesh, ids[name]);
    const array = type === "Float" ? new decode.DracoFloat32Array() : new decode.DracoUInt8Array();
    const reader = type === "Float" ? "Float" : type;
    assert(decoder["GetAttribute" + reader + "ForAllPoints"](mesh, attribute, array));
    attrs[name] = { component, normalized, data: Array.from({ length: array.size() }, (_, i) => array.GetValue(i)) };
    decode.destroy(array);
}
const list = [];
const triangle = new decode.DracoInt32Array();
for (let i = 0; i < mesh.num_faces(); ++i) {
    assert(decoder.GetFaceFromMesh(mesh, i, triangle));
    list.push(triangle.GetValue(0), triangle.GetValue(1), triangle.GetValue(2));
}
const strip = new decode.DracoInt32Array();
assert(decoder.GetTriangleStripsFromMesh(mesh, strip) > 0);
const stripIndices = Array.from({ length: strip.size() }, (_, i) => strip.GetValue(i));
for (const value of [strip, triangle, mesh, decoder]) decode.destroy(value);

const path = new URL("./assets/", import.meta.url);
const extension = "KHR_draco_mesh_compression";
const bytes = (values, component) => Buffer.from(
    (component === 5121 ? new Uint8Array(values)
        : component === 5123 ? new Uint16Array(values) : new Float32Array(values)).buffer);

function makeAsset({ compressedGeometry, fallback = true, stripMode = false, repeatedKeys = false, invalid = "" }) {
    const model = {
        asset: { version: "2.0" },
        scene: 0,
        scenes: [{ nodes: [0, 2, 3, 4] }],
        nodes: [{ name: "RootJoint", children: [1], translation: [-0.85, 0, 0] }, { name: "BendJoint" },
            { name: "Deform", mesh: 0, skin: 0, translation: [-0.85, 0, 0] },
            { name: "Copy", mesh: 0, skin: 1, translation: [0.85, 0, 0] },
            { name: "CopyRootJoint", children: [5], translation: [0.85, 0, 0] }, { name: "CopyBendJoint" }],
        meshes: [{ name: "Ribbon", weights: [0], extras: { targetNames: ["Lift"] }, primitives: [] }],
        skins: [{ skeleton: 0, joints: [0, 1] }, { skeleton: 4, joints: [4, 5] }],
        materials: [{ pbrMetallicRoughness: { baseColorFactor: [0.85, 0.80, 0.92, 1],
            roughnessFactor: 0.65, metallicFactor: 0.1 } }],
        animations: [],
        accessors: [], bufferViews: [], buffers: [],
    };
    const blocks = [];
    let offset = 0;
    function view(buffer) {
        const index = model.bufferViews.length;
        model.bufferViews.push({ buffer: 0, byteOffset: offset, byteLength: buffer.length });
        const padding = (4 - buffer.length % 4) % 4;
        blocks.push(buffer, Buffer.alloc(padding));
        offset += buffer.length + padding;
        return index;
    }
    function accessor(values, componentType, type, options = {}, stored = true) {
        const width = { SCALAR: 1, VEC2: 2, VEC3: 3, VEC4: 4, MAT4: 16 }[type];
        const index = model.accessors.length;
        const stream = { componentType, type, count: values.length / width, ...options };
        if (stored) stream.bufferView = view(bytes(values, componentType));
        model.accessors.push(stream);
        return index;
    }
    const xyz = attrs.POSITION.data;
    const minimum = [0, 1, 2].map(component => Math.min(...xyz.filter((_, i) => i % 3 === component)));
    const maximum = [0, 1, 2].map(component => Math.max(...xyz.filter((_, i) => i % 3 === component)));
    const prim = { attributes: {}, indices: accessor(stripMode ? stripIndices : list, 5123, "SCALAR",
        {}, fallback), material: 0, mode: stripMode ? 5 : 4 };
    for (const [name, , , width] of specs) {
        const { component, normalized, data } = attrs[name];
        const options = normalized ? { normalized } : {};
        if (name === "POSITION") Object.assign(options, { min: minimum, max: maximum });
        prim.attributes[name] = accessor(data, component, "VEC" + width, options, fallback);
    }
    const secondUv = [];
    const lift = [];
    for (let i = 0; i < xyz.length; i += 3) {
        secondUv.push((xyz[i] + 1) * 0.5, (xyz[i + 1] + 1) * 0.5);
        lift.push(0, xyz[i] > 0.25 ? 0.32 : 0, 0);
    }
    prim.attributes.TEXCOORD_1 = accessor(secondUv, 5126, "VEC2");
    prim.targets = [{ POSITION: accessor(lift, 5126, "VEC3",
        { min: [0, 0, 0], max: [0, Math.fround(0.32), 0] }) }];
    if (compressedGeometry) {
        model.extensionsUsed = [extension];
        if (!fallback) model.extensionsRequired = [extension];
        const payload = invalid === "truncated" ? compressed.subarray(0, 15) : compressed;
        prim.extensions = { [extension]: { bufferView: view(payload), attributes: { ...ids } } };
        if (invalid === "id") prim.extensions[extension].attributes.POSITION = 0xffffffff;
    }
    const inverseBind = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1];
    const inverseBinds = accessor([...inverseBind, ...inverseBind], 5126, "MAT4");
    model.skins.forEach(skin => { skin.inverseBindMatrices = inverseBinds; });
    const time = accessor([0, 1], 5126, "SCALAR", { min: [0], max: [1] });
    const bendTimes = repeatedKeys ? accessor([0, 0, 0.5, 0.5, 1], 5126, "SCALAR",
        { min: [0], max: [1] }) : time;
    const bendPositions = repeatedKeys
        ? [0, 0, 0, 0, 0.1, 0, 0, 0.2, 0, 0, 0.4, 0, 0, 0.6, 0] : [0, 0, 0, 0.1, 0.31, 0];
    model.animations.push({ name: "Lift and bend",
        samplers: [
            { input: time, output: accessor([0, 1], 5126, "SCALAR") },
            { input: bendTimes, output: accessor(bendPositions, 5126, "VEC3") },
        ],
        channels: [
            { sampler: 0, target: { node: 2, path: "weights" } },
            { sampler: 1, target: { node: 1, path: "translation" } },
        ],
    });
    model.meshes[0].primitives.push({ ...prim });
    return [model, Buffer.concat(blocks)];
}

async function writeAsset(name, options) {
    const [model, bin] = makeAsset(options);
    model.buffers = [{ byteLength: bin.length }];
    if (name.endsWith(".gltf")) {
        model.buffers[0].uri = "data:application/octet-stream;base64," + bin.toString("base64");
        await writeFile(new URL(name, path), JSON.stringify(model) + "\n");
        return;
    }
    const json = Buffer.from(JSON.stringify(model));
    const aligned = Buffer.concat([json, Buffer.alloc((4 - json.length % 4) % 4, 32)]);
    const header = Buffer.alloc(20);
    header.write("glTF");
    header.writeUInt32LE(2, 4);
    header.writeUInt32LE(28 + aligned.length + bin.length, 8);
    header.writeUInt32LE(aligned.length, 12);
    header.write("JSON", 16);
    const binary = Buffer.alloc(8);
    binary.writeUInt32LE(bin.length);
    binary.write("BIN\0", 4);
    await writeFile(new URL(name, path), Buffer.concat([header, aligned, binary, bin]));
}

await writeAsset("gltf-draco.glb", { compressedGeometry: true, fallback: false });
await writeAsset("gltf-draco.gltf", { compressedGeometry: true });
await writeAsset("gltf-draco-raw.gltf", { compressedGeometry: false });
await writeAsset("gltf-draco-strip.glb", { compressedGeometry: true, fallback: false, stripMode: true });
await writeAsset("gltf-draco-repeated-times.gltf", { compressedGeometry: true, fallback: false, repeatedKeys: true });
await writeAsset("gltf-draco-truncated.gltf", { compressedGeometry: true, fallback: false, invalid: "truncated" });
await writeAsset("gltf-draco-invalid-id.gltf", { compressedGeometry: true, fallback: false, invalid: "id" });
