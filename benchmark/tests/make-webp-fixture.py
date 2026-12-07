"""Build matching WebP and decoded PNG glTF fixtures with the upstream libwebp tools."""

from __future__ import annotations

import argparse
from base64 import b64encode
from pathlib import Path
import json
import struct
import subprocess
from tempfile import TemporaryDirectory
import zlib


def png_chunk(kind: bytes, payload: bytes) -> bytes:
    """Return a PNG chunk with its length and checksum."""
    return struct.pack(">I", len(payload)) + kind + payload + struct.pack(">I", zlib.crc32(kind + payload))


def source_image() -> bytes:
    """Build a small, asymmetric RGBA image with opaque, partial and transparent texels."""
    width, height = 13, 9
    rows = bytearray()
    for y in range(height):
        rows.append(0)
        for x in range(width):
            rgb = ((238, 54, 41) if x < 6 else (44, 202, 99)) if y < 4 else (
                (55, 113, 232) if x < 6 else (230, 188, 29))
            alpha = 255 if y < 4 else (151 if x < 8 else 63)
            if x == 12 and y > 5:
                alpha = 0
            rows.extend((*rgb, alpha))
    return b"\x89PNG\r\n\x1a\n" + png_chunk(
        b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)
    ) + png_chunk(b"IDAT", zlib.compress(rows, 9)) + png_chunk(b"IEND", b"")


def uri(mime: str, data: bytes) -> str:
    """Embed a compact fixture stream as a glTF data URI."""
    return f"data:{mime};base64," + b64encode(data).decode("ascii")


def glb(model: dict, binary: bytes) -> bytes:
    """Pack a model and its aligned payload into a GLB container."""
    encoded = json.dumps(model, separators=(",", ":")).encode("ascii")
    encoded += b" " * (-len(encoded) % 4)
    return (
        struct.pack("<4sII", b"glTF", 2, 28 + len(encoded) + len(binary))
        + struct.pack("<I4s", len(encoded), b"JSON")
        + encoded
        + struct.pack("<I4s", len(binary), b"BIN\0")
        + binary
    )


def build_model(
    kind: str, images: tuple[bytes, bytes], fallback_png: bytes, shared_role: bool = False
) -> tuple[dict, bytes]:
    """Build three cards exercising straight alpha, alpha test and PBR color-space routing."""
    webp_extension = "EXT_texture_webp"
    model: dict = {
        "asset": {"version": "2.0"},
        "scene": 0,
        "scenes": [{"nodes": [0, 1, 2]}],
        "extensionsUsed": ["KHR_materials_unlit", "KHR_texture_transform"],
        "nodes": [],
        "meshes": [],
        "images": [],
        "samplers": [{"magFilter": 9728, "minFilter": 9728, "wrapS": 33071, "wrapT": 33071}],
        "textures": [],
        "bufferViews": [],
        "accessors": [],
        "buffers": [],
    }
    payload = bytearray()

    def view(values: bytes) -> int:
        index = len(model["bufferViews"])
        model["bufferViews"].append(
            {"buffer": 0, "byteOffset": len(payload), "byteLength": len(values)}
        )
        payload.extend(values)
        payload.extend(b"\0" * (-len(values) % 4))
        return index

    def accessor(values: list[float] | list[int], shape: str, component: int) -> int:
        width = {"SCALAR": 1, "VEC2": 2, "VEC3": 3}[shape]
        fmt = "f" if component == 5126 else "H"
        index = len(model["accessors"])
        entry = {"bufferView": view(struct.pack("<" + fmt * len(values), *values)),
                 "count": len(values) // width, "componentType": component, "type": shape}
        if shape == "VEC3" and index == 0:
            entry.update({"min": [-20, -31, 0], "max": [20, 31, 0]})
        model["accessors"].append(entry)
        return index

    positions = accessor([-20, -31, 0, 20, -31, 0, 20, 31, 0, -20, 31, 0], "VEC3", 5126)
    normals = accessor([0, 0, 1] * 4, "VEC3", 5126)
    first_uv = accessor([0, 1, 1, 1, 1, 0, 0, 0], "VEC2", 5126)
    second_uv = accessor([1, 1, 0, 1, 0, 0, 1, 0], "VEC2", 5126)
    indices = accessor([0, 1, 2, 0, 2, 3], "SCALAR", 5123)
    attrs = {"POSITION": positions, "NORMAL": normals,
             "TEXCOORD_0": first_uv, "TEXCOORD_1": second_uv}
    for i, x in enumerate((25, 72, 119)):
        model["nodes"].append({"name": ("WebpBlend", "WebpMask", "WebpPbr")[i],
                              "translation": [x, 48, 0], "mesh": i})
        model["meshes"].append({"primitives": [
            {"attributes": attrs, "indices": indices, "material": i}]})

    if kind != "png":
        model["extensionsUsed"].append(webp_extension)
    if kind == "glb":
        model["extensionsRequired"] = [webp_extension]
    for i, data in enumerate(images):
        if kind == "glb":
            image = {"bufferView": view(data), "mimeType": "image/webp"}
        elif kind == "gltf" and i == 0:
            image = {"uri": "webp-lossless.webp"}
        else:
            image = {"uri": uri("image/webp" if kind == "gltf" else "image/png", data)}
        model["images"].append(image)
        if kind == "png":
            texture = {"sampler": 0, "source": i}
        else:
            texture = {"sampler": 0, "extensions": {webp_extension: {"source": i}}}
            if kind == "gltf":
                texture["source"] = 2
        model["textures"].append(texture)
    if kind == "gltf":
        # A visible sentinel detects accidental selection of a present core fallback.
        model["images"].append({"uri": uri("image/png", fallback_png)})

    # Three.js r187 interns texture instances by image and sampler index. A distinct sampler
    # index with identical settings preserves the intended linear data binding in its reference.
    if not shared_role:
        model["samplers"].append(dict(model["samplers"][0]))
        model["textures"].append({**model["textures"][0], "sampler": 1})
    model["materials"] = [
        {"alphaMode": "BLEND", "pbrMetallicRoughness": {"baseColorTexture": {"index": 0}},
         "extensions": {"KHR_materials_unlit": {}}},
        {"alphaMode": "MASK", "alphaCutoff": 0.5,
         "pbrMetallicRoughness": {"baseColorTexture": {"index": 1}},
         "extensions": {"KHR_materials_unlit": {}}},
        {"pbrMetallicRoughness": {"baseColorTexture": {"index": 0},
                                 "metallicRoughnessTexture": {"index": 0 if shared_role else 2},
                                 "metallicFactor": 0.4, "roughnessFactor": 0.88},
         "emissiveFactor": [0.11, 0.08, 0.05],
         "emissiveTexture": {"index": 0, "extensions": {"KHR_texture_transform": {
             "texCoord": 1, "scale": [0.5, 1], "offset": [0.25, 0]}}}},
    ]
    model["buffers"] = [{"byteLength": len(payload)}]
    if kind != "glb":
        model["buffers"][0]["uri"] = uri("application/octet-stream", payload)
    return model, bytes(payload)


def main() -> None:
    """Encode the fixtures with the specified tools and clean their intermediate files."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cwebp", default="cwebp")
    parser.add_argument("--dwebp", default="dwebp")
    args = parser.parse_args()
    assets = Path(__file__).with_name("assets")
    with TemporaryDirectory(prefix="nxr-webp-fixtures-") as temporary:
        work = Path(temporary)
        raw = work / "source.png"
        raw.write_bytes(source_image())
        encoded: dict[str, bytes] = {}
        decoded: dict[str, bytes] = {}
        for name, flags in {"lossless": ["-lossless", "-exact"],
                            "lossy": ["-q", "72", "-alpha_q", "100"]}.items():
            texture = work / f"webp-{name}.webp"
            clean = work / f"webp-{name}.png"
            subprocess.run([args.cwebp, "-quiet", "-m", "6", *flags, str(raw),
                            "-o", str(texture)], check=True)
            subprocess.run([args.dwebp, "-quiet", str(texture), "-o", str(clean)], check=True)
            encoded[name] = texture.read_bytes()
            decoded[name] = clean.read_bytes()
        (assets / "webp-lossless.webp").write_bytes(encoded["lossless"])
        sentinel = png_chunk(b"IHDR", struct.pack(">IIBBBBB", 1, 1, 8, 6, 0, 0, 0))
        sentinel = b"\x89PNG\r\n\x1a\n" + sentinel + png_chunk(
            b"IDAT", zlib.compress(bytes((0, 255, 0, 255, 255)))) + png_chunk(b"IEND", b"")
        for kind, name in (("gltf", "gltf-webp.gltf"), ("glb", "gltf-webp.glb"),
                           ("png", "gltf-webp-control.gltf"),
                           ("gltf", "gltf-webp-shared-role.gltf")):
            textures = decoded if kind == "png" else encoded
            model, binary = build_model(kind, (textures["lossless"], textures["lossy"]), sentinel,
                                        shared_role="shared-role" in name)
            (assets / name).write_bytes(glb(model, binary) if kind == "glb" else
                                        (json.dumps(model, separators=(",", ":")) + "\n").encode())


if __name__ == "__main__":
    main()
