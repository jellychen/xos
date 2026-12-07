# RobotExpressive

`RobotExpressive.glb` is the Three.js r187 sample asset. Tomás Laulhé (Quaternius) created the model. Don McCurdy added the face morph targets and prepared the glTF conversion. The asset is offered under CC0 1.0. [Pinned model and upstream credits](https://github.com/mrdoob/three.js/tree/r187/examples/models/gltf/RobotExpressive) · [CC0 1.0](https://creativecommons.org/publicdomain/zero/1.0/)

SHA-256 `047f5e5fb3bb6d378bd1df16ca6137f2a596c99b3a1b5690b4020c05aaf6f319`

## Face Cap

The complex face sample uses the Face Cap model by Bannaflak credited in the Three.js example. The pinned GLB has 52 named face targets and four animation clips for the face, head and eyes. The native close-up plays the face weight clip. [Three.js r187 example and credits](https://github.com/mrdoob/three.js/blob/r187/examples/webgl_morphtargets_face.html) · [Upstream Face Cap GLB](https://github.com/mrdoob/three.js/blob/r187/examples/models/gltf/facecap.glb)

The viewer loads the original GLB with its embedded Basis KTX2 texture, authored mip levels, texture transform, and Meshopt-compressed geometry and animation. Save it under the viewer's default filename or pass its path explicitly with `--morph-demo=FILE.glb`.

```sh
mkdir -p build/model-reference
curl -fL https://raw.githubusercontent.com/mrdoob/three.js/r187/examples/models/gltf/facecap.glb \
    -o build/model-reference/FaceCap-r187.glb
xmake run -P . viewer --facecap-demo
```

`prepare-facecap.mjs` remains available for comparison captures on a PNG texture. It uses Node.js 22.15 or newer and a local Three.js r187 package to transcode the KTX2 base level and bake its UV transform. The two PNG-based variants are 431,520 bytes with Meshopt and 2,016,468 bytes with `--expand-meshopt`. In the Angry and Recorded poses at `--pose=0.25`, comparisons between those variants on macOS Metal, ANGLE GLES and Vulkan had mean absolute RGB channel differences below 0.006 on the 8-bit scale. The largest channel difference was 11. Native and WebAssembly decoding produced small differences in the octahedral normals and quaternion streams.
