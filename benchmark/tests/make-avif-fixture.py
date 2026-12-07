"""Regenerate the AVIF loader fixtures with upstream avifenc (tested with 1.3.0)."""

from base64 import b64encode
import json
from pathlib import Path
from struct import pack
from subprocess import run
from sys import argv
from tempfile import TemporaryDirectory
from zlib import compress, crc32


def png(width, height, pixel):
    """Write top-down straight RGBA pixels with an unfiltered scanline per row."""
    def chunk(tag, data):
        return pack(">I", len(data)) + tag + data + pack(">I", crc32(tag + data))

    rows = [b"\x00" + b"".join(bytes(pixel(x, y)) for x in range(width)) for y in range(height)]
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", pack(">2I5B", width, height, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", compress(b"".join(rows))) + chunk(b"IEND", b""))


def data_uri(mime, data):
    """Embed a binary fixture as a complete glTF URI."""
    return f"data:{mime};base64,{b64encode(data).decode('ascii')}"


def main(encoder):
    """Build the standalone fixtures and a scene that exercises all three image sources."""
    output = Path(__file__).resolve().parent / "assets"
    orientation = output / "avif-orientation.avif"
    with TemporaryDirectory(prefix="nxr-avif-fixture-") as directory:
        source = Path(directory) / "source.png"
        source.write_bytes(png(12, 8, lambda x, y: (40 + 10*x, 25 + 17*y, 37 + x + y, 64 + 7*x + 3*y)))
        run([encoder, "--jobs", "1", "--lossless", "--cicp", "1/13/0", "--crop", "1,2,8,4",
             "--irot", "1", "--imir", "1", str(source), str(orientation)], check=True)
        source.write_bytes(png(12, 8, lambda x, y: (70, 130, 180, 181)))
        run([encoder, "--jobs", "1", "--depth", "10", "--yuv", "420", "--range", "limited",
             "--cicp", "1/13/1", "--qcolor", "95", "--qalpha", "100", str(source),
             str(output / "avif-limited.avif")], check=True)

    encoded = orientation.read_bytes()
    positions = pack("<9f", 0, 0, 0, 1, 0, 0, 0, 1, 0)
    coordinates = pack("<6f", 0, 1, 1, 1, 0, 0)
    binary = positions + coordinates + encoded
    model = {
        "asset": {"version": "2.0"},
        "extensionsUsed": ["EXT_texture_avif"],
        "scene": 0,
        "scenes": [{"nodes": [0, 1, 2]}],
        "nodes": [{"name": name, "mesh": i} for i, name in enumerate(("External", "DataUri", "BufferView"))],
        "meshes": [{"primitives": [{"attributes": {"POSITION": 0, "TEXCOORD_0": 1}, "material": i}]}
                   for i in range(3)],
        "materials": [{"pbrMetallicRoughness": {"baseColorTexture": {"index": i},
                                                "metallicRoughnessTexture": {"index": i}}}
                      for i in range(3)],
        "textures": [{"source": 3, "extensions": {"EXT_texture_avif": {"source": i}}} for i in range(3)],
        "images": [{"uri": orientation.name}, {"uri": data_uri("image/avif", encoded)},
                   {"bufferView": 2, "mimeType": "image/avif"},
                   {"uri": data_uri("image/png", png(1, 1, lambda x, y: (255, 0, 255, 255)))}],
        "accessors": [{"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3",
                       "min": [0, 0, 0], "max": [1, 1, 0]},
                      {"bufferView": 1, "componentType": 5126, "count": 3, "type": "VEC2"}],
        "bufferViews": [{"buffer": 0, "byteOffset": offset, "byteLength": len(data)}
                        for offset, data in ((0, positions), (len(positions), coordinates),
                                             (len(positions) + len(coordinates), encoded))],
        "buffers": [{"byteLength": len(binary), "uri": data_uri("application/octet-stream", binary)}],
    }
    (output / "gltf-avif.gltf").write_text(json.dumps(model, separators=(",", ":")) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main(argv[1] if len(argv) == 2 else "avifenc")
