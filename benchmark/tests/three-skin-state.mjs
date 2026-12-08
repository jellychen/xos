/**
 * @file three-skin-state.mjs
 * @brief Gate pixel comparisons on matched glTF skin data and evaluated animation poses.
 */

/**
 * @brief Split a capture into independently loaded mesh records.
 */
function ReadMeshes(capture) {
    const meshes = [];
    let mesh;
    for (const line of capture.trimEnd().split("\n")) {
        const [tag, ...fields] = line.split("\t");
        if (tag === "mesh") {
            mesh = { name: fields[0] ?? "", joints: [], vertices: [], indices: [] };
            meshes.push(mesh);
        } else if (tag === "joint") {
            mesh.joints.push([fields[0], ...fields.slice(1).map(Number)]);
        } else if (tag === "vertex") {
            mesh.vertices.push(fields.map(Number));
        } else if (tag === "indices") {
            mesh.indices = fields.map(Number);
        } else {
            throw new Error("Unknown skin record " + tag);
        }
    }
    // Native draws are material-sorted. Compare primitives by their source vertex streams.
    return meshes.sort((a, b) => a.name.localeCompare(b.name, "en") ||
        a.vertices.length - b.vertices.length ||
        a.indices.length - b.indices.length || a.vertices[0][0] - b.vertices[0][0] ||
        a.vertices[0][1] - b.vertices[0][1] || a.vertices[0][2] - b.vertices[0][2]);
}

/**
 * @brief Require identical topology, joint order and indices, allowing float rounding in poses.
 * @param {string} reference Stock GLTFLoader and AnimationMixer capture.
 * @param {string} native Native scene planner capture.
 * @returns {object} Counts and maximum absolute errors across the accepted meshes.
 */
export function CompareSkinState(reference, native) {
    const expected = ReadMeshes(reference);
    const actual = ReadMeshes(native);
    if (!expected.length || actual.length !== expected.length) {
        throw new Error(`Skinned mesh count differs (${actual.length}, expected ${expected.length})`);
    }
    const maxima = { bind: 0, pose: 0, weight: 0, deformed: 0 };
    const observe = (label, index, field, a, b) => {
        const delta = Math.abs(a - b);
        const allowance = field === "deformed" || field === "pose" ? 2e-5 : 2e-6;
        if (!Number.isFinite(delta) || delta > allowance * Math.max(1, Math.abs(a))) {
            throw new Error(`${label} ${index} ${field} differs (${b}, expected ${a})`);
        }
        maxima[field] = Math.max(maxima[field], delta);
    };
    let joints = 0;
    let vertices = 0;
    let triangles = 0;
    for (const [index, mesh] of expected.entries()) {
        const sample = actual[index];
        const label = `Skin mesh ${index}`;
        if (mesh.name !== sample.name || mesh.joints.length !== sample.joints.length ||
            mesh.vertices.length !== sample.vertices.length ||
            mesh.indices.length !== sample.indices.length ||
            mesh.indices.some((value, i) => value !== sample.indices[i])) {
            throw new Error(label + " triangle topology, vertex count or palette size differs");
        }
        joints += mesh.joints.length;
        vertices += mesh.vertices.length;
        triangles += (mesh.indices.length || mesh.vertices.length) / 3;
        for (const [i, joint] of mesh.joints.entries()) {
            const other = sample.joints[i];
            if (joint.length !== 34 || other.length !== 34 || joint[0] !== other[0] || joint[1] !== other[1]) {
                throw new Error(`${label} joint ${i} name or parent differs (${other.slice(0, 2)}, expected ${joint.slice(0, 2)})`);
            }
            for (let c = 2; c < joint.length; ++c) {
                observe(label + " joint", i, c < 18 ? "bind" : "pose", joint[c], other[c]);
            }
        }
        for (const [i, vertex] of mesh.vertices.entries()) {
            const other = sample.vertices[i];
            if (vertex.length !== 14 || other.length !== 14 ||
                vertex.slice(0, 3).some((value, c) => Math.fround(value) !== Math.fround(other[c])) ||
                vertex.slice(3, 7).some((value, c) => value !== other[c + 3])) {
                throw new Error(`${label} vertex ${i} source position or joint indices differ`);
            }
            for (let c = 7; c < vertex.length; ++c) {
                observe(label + " vertex", i, c < 11 ? "weight" : "deformed", vertex[c], other[c]);
            }
        }
    }
    return { meshes: expected.length, joints, vertices, triangles, ...maxima };
}
