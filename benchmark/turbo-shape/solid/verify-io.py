"""Compare the framed exchange corpus against upstream readers and independent decoders."""

import argparse
from array import array
import base64
import csv
import hashlib
import io
import json
import math
from pathlib import Path
import re
import struct
import subprocess
import tempfile
import xml.etree.ElementTree as ET
import zipfile


CORE = "{http://schemas.microsoft.com/3dmanufacturing/core/2015/02}"
FT = "{https://github.com/bherbruck/solidcraft/formats/3mf-face-tags/2026/10}"
FACES = [(0, 2, 1), (0, 1, 3), (0, 3, 2), (1, 2, 3)]
CONTROL = ("step-a", "step-b", "step-c", "iges-a", "iges-b", "iges-c")
OTHER = ("dxf-a", "dxf-b", "3mf", "3mf-tagged", "glb", "gltf")
READERS = ("xyz", "pts", "asc", "ply", "pcd", "stl", "stla", "obj")


def require(condition, message):
    if not condition:
        raise ValueError(message)


def frames(path, count):
    """Require a nonempty payload for every case and reject any extra frames."""
    with path.open("rb") as stream:
        for _ in range(count):
            size, = struct.unpack("<I", stream.read(4))
            require(0 < size <= 64 << 20, "Invalid frame size")
            data = stream.read(size)
            require(len(data) == size, "Short frame")
            yield data
        require(not stream.read(1), f"Unexpected data after {count} cases")


def digest(path, name, count):
    """Ignore only the two generated dates of IGES global records."""
    if name not in CONTROL[3:]:
        return hashlib.sha256(path.read_bytes()).hexdigest()
    out = hashlib.sha256()
    for frame in frames(path, count):
        rows = frame.splitlines(keepends=True)
        for i, row in enumerate(rows):
            if row[72:73] == b"G":
                rows[i] = re.sub(rb"15H[0-9]{8}\.[0-9]{6}", b"15H00000000.000000", row)
        out.update(struct.pack("<I", len(frame)))
        out.update(b"".join(rows))
    return out.hexdigest()


def points(index, tagged):
    x = index - 2500
    tip = x + 1 + (index % 7) / 8
    if tagged:
        tip = math.nextafter(tip, math.inf)
    return [(x, 0, 0), (tip, 0, 0), (x, 2 + (index % 13) / 4, 0), (x, 0, 1 + (index % 17) / 2)]


def manufacturing(data, index, tagged):
    """Reopen every package and verify vertex order, triangle tags and build references."""
    with zipfile.ZipFile(io.BytesIO(data)) as archive:
        require(archive.testzip() is None, "CRC failure")
        doc = ET.fromstring(archive.read("3D/3dmodel.model"))
    require(doc.get("unit") == "millimeter", "Wrong 3MF unit")
    obj, = doc.findall(f"{CORE}resources/{CORE}object")
    item, = doc.findall(f"{CORE}build/{CORE}item")
    require(obj.get("id") == item.get("objectid") and not item.get("transform"), "Placement")
    vertices = obj.findall(f"{CORE}mesh/{CORE}vertices/{CORE}vertex")
    faces = obj.findall(f"{CORE}mesh/{CORE}triangles/{CORE}triangle")
    coords = [tuple(float(v.get(k)) for k in "xyz") for v in vertices]
    require(coords == points(index, tagged), "3MF vertex precision or order")
    corners = [tuple(int(f.get(k)) for k in ("v1", "v2", "v3")) for f in faces]
    require(corners == FACES, "3MF winding")
    if tagged:
        require(obj.get("name") == f"shape-{index}" and obj.get(FT + "faces") == "7", "Body tags")
        require([int(t.get(FT + "face")) for t in faces] == [(index + i) % 7 for i in range(4)],
                "Source face number")


def scene(data, index, binary):
    """Follow glTF accessors using their declared byte ranges and scalar types."""
    if binary:
        magic, version, size, n, kind = struct.unpack_from("<4sIII4s", data)
        require((magic, version, size, kind) == (b"glTF", 2, len(data), b"JSON"), "GLB header")
        doc = json.loads(data[20:20 + n])
        size, kind = struct.unpack_from("<I4s", data, 20 + n)
        payload = data[28 + n:]
        require(kind == b"BIN\0" and len(payload) == size, "GLB payload")
    else:
        doc = json.loads(data)
        payload = base64.b64decode(doc["buffers"][0]["uri"].split(",")[1], validate=True)
    require(doc["asset"]["version"] == "2.0" and doc["buffers"][0]["byteLength"] == len(payload),
            "glTF buffer length")
    node, = doc["scenes"][doc["scene"]]["nodes"]
    require(doc["nodes"][node] == {"mesh": 0}, "glTF world transform")
    primitive, = doc["meshes"][0]["primitives"]
    require(primitive.get("mode", 4) == 4, "glTF triangle mode")

    def read(accessor, kind, component, n, fmt):
        attribute = doc["accessors"][accessor]
        require((attribute["type"], attribute["componentType"], attribute["count"]) ==
                (kind, component, n), "glTF component layout")
        view = doc["bufferViews"][attribute["bufferView"]]
        require(view["buffer"] == 0 and view["byteLength"] == struct.calcsize(fmt), "glTF view")
        offset = view.get("byteOffset", 0) + attribute.get("byteOffset", 0)
        return struct.unpack_from(fmt, payload, offset)

    positions = read(primitive["attributes"]["POSITION"], "VEC3", 5126, 4, "<12f")
    indices = read(primitive["indices"], "SCALAR", 5125, 12, "<12I")
    require(positions == sum(points(index, False), ()), "glTF positions")
    require(indices == sum(FACES, ()), "glTF winding")


def dxf(data, index, rational):
    """Inspect the actual group-code stream independently of the C++ curve reader."""
    lines = data.decode("ascii").splitlines()
    groups = list(zip(map(int, lines[::2]), lines[1::2], strict=True))
    first = groups.index((0, "SPLINE"))
    require(groups[-2:] == [(0, "ENDSEC"), (0, "EOF")], "Incomplete DXF")

    def numbers(code):
        return [float(v) for k, v in groups[first:] if k == code]

    require(numbers(71) == [2] and numbers(72) == [6] and numbers(73) == [3], "DXF sizes")
    require(numbers(40) == [0, 0, 0, 1, 1, 1], "DXF basis")
    weights = [1, 1 + (1 + index % 15) / 16, 1] if rational else []
    require(numbers(41) == weights, "DXF weights")
    x = index - 2500
    require(numbers(10) == [x, x + 2, x + 1] and numbers(20) == [-1, 1, 4] and
            numbers(30) == [0, 2, -2], "DXF control positions")


def independent(path, name, count):
    for i, data in enumerate(frames(path, count)):
        try:
            if name.startswith("dxf"):
                dxf(data, i, name == "dxf-b")
            elif name.startswith("3mf"):
                manufacturing(data, i, name == "3mf-tagged")
            else:
                scene(data, i, name == "glb")
        except Exception as exc:
            raise ValueError(f"{name} case {i}: {exc}") from exc


def nets(stream, count):
    """Produce the homogeneous nets in the native format used by the SMLib harness."""
    for kind in range(3):
        for case in range(count):
            p, q = 1 + (case + kind * 2) % 5, 1 + (case // 5 + kind) % 4
            print(p + 1, q + 1, p, q, 5, 3, file=stream)
            for n in (p + 1, q + 1):
                print(*([0] * n + [1] * n), file=stream)
            for j in range(q + 1):
                for i in range(p + 1):
                    w = 1 + ((i + 5 * j + case) % 7) / 8 if kind else 1
                    z = ((case + 11 * i + 17 * j) % 31 - 15) / 8
                    print((case - 2500 + i / 8) * w, j * w / 2, z * w, w, file=stream)
            print("0 .25 .5 .75 1\n0 .375 1", file=stream)


def compare_points(tmp, args):
    """Also compare TS and SMLib directly to the samples from decoded STEP and IGES."""
    source = tmp / "nets.txt"
    with source.open("w") as stream:
        nets(stream, args.count)
    positions = {}
    for label, exe in (("ts", args.cpp), ("smlib", args.smlib)):
        path = tmp / f"{label}.bin"
        subprocess.run([exe, source, path, "1"], stdout=subprocess.DEVNULL, check=True)
        jets = array("d", path.read_bytes())
        require(len(jets) == args.count * 3 * 15 * 18, "Unexpected number of evaluations")
        positions[label] = jets
    errors = {}
    for lane, name in enumerate(CONTROL):
        decoded = array("d", (tmp / (name + ".points")).read_bytes())
        require(len(decoded) == 45 * args.count, "Incomplete upstream sample stream")
        start = (lane % 3) * args.count * 15 * 18
        error = 0.0
        for i, value in enumerate(decoded):
            # The native grid loops over V outside U. The exchange oracle loops over U first.
            sample, channel = divmod(i, 3)
            case, station = divmod(sample, 15)
            u, v = divmod(station, 3)
            offset = start + (case * 15 + v * 5 + u) * 18 + channel
            a, b = positions["ts"][offset], positions["smlib"][offset]
            delta = max(abs(a - b), abs(a - value), abs(b - value))
            require(all(map(math.isfinite, (a, b, value))) and delta < 1e-10,
                    (name, case, u, v, channel, a, b, value))
            error = max(error, delta)
        errors[name] = error
    return errors


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("corpus", type=Path)
    parser.add_argument("reference", type=Path)
    parser.add_argument("cpp", type=Path)
    parser.add_argument("smlib", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--compare", type=Path, nargs="+", required=True)
    parser.add_argument("--count", type=int, default=5000)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as scratch:
        tmp = Path(scratch)
        rust = subprocess.check_output([args.reference, args.corpus, str(args.count), tmp], text=True)
        reference = {r["lane"]: r for r in csv.DictReader(io.StringIO(rust))}
        require(set(reference) == set(CONTROL + READERS), "Missing reference lanes")
        errors = compare_points(tmp, args)
    with (args.corpus / "timing.csv").open() as stream:
        timing = list(csv.DictReader(stream))
    require(len(timing) == 20 and {r["lane"] for r in timing} == set(CONTROL + OTHER + READERS),
            "Missing exchange lanes")
    rows = []
    for item in timing:
        name = item["lane"]
        require(int(item["cases"]) == args.count, (name, "Wrong case count"))
        file = args.corpus / f"{name}.bin"
        fingerprint = digest(file, name, args.count)
        for alternate in args.compare:
            require(digest(alternate / file.name, name, args.count) == fingerprint,
                    (name, alternate, "Output mismatch"))
        if name in OTHER:
            independent(file, name, args.count)
            test = "group codes" if name.startswith("dxf") else "ZIP XML" if name.startswith("3mf") else "JSON binary"
            analytic = ""
        else:
            require(int(reference[name]["cases"]) == args.count, name)
            test = "SolidCore STEP" if name.startswith("step") else "SolidCore entity 128" if name.startswith("iges") else "SolidCraft reader function"
            analytic = reference[name]["max_position_error"]
        rows.append([name, args.count, args.count, test, analytic, errors.get(name, ""),
                     item["bytes"], item["encode_ns"], item["decode_ns"], fingerprint])
    with args.output.open("w", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(("lane", "valid", "rejected", "reference", "upstream_vs_analytic",
                         "max_position_difference_3_engines", "bytes", "encode_ns", "decode_ns",
                         "normalized_sha256"))
        writer.writerows(rows)
    print(len(rows) * args.count, "exchanges verified,", len(reference) * args.count,
          "upstream checks, worst pairwise position difference", max(errors.values()))


if __name__ == "__main__":
    main()
