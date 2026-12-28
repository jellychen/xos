"""Package unmodified raw buffers, benchmark measurements and strict audits for offline review."""

import argparse
import base64
import hashlib
import json
import math
import runpy
import statistics
from pathlib import Path
import zlib


def load(path):
    """Load a UTF-8 JSON file produced during this run."""
    return json.loads(path.read_text(encoding="utf-8"))


def encode(path, count):
    """Verify frame length before losslessly compressing the original linear RGBA32F bytes."""
    if path.stat().st_size != count * 16:
        raise ValueError(f"Incomplete frame {path}")
    return base64.b64encode(zlib.compress(path.read_bytes(), 6)).decode("ascii")


def playback_frames(root, study, comparisons):
    """Attach the measured linear bytes and default EEVEE reference where available."""
    if not comparisons:
        return
    first = root / comparisons[0]["backend"]
    if not first.is_dir():
        return
    sources = {(row["backend"], row["preset"]): row for row in study}
    for result in comparisons:
        if result["highQualityNormals"]:
            continue
        driver, preset, label = (result[key] for key in ("backend", "preset", "label"))
        native = (root / driver / preset / (label + ".rgba")).read_bytes()
        reference = (first / preset / label / "default.rgba").read_bytes()
        source = sources[driver, preset]
        if (len(native) != 1280 * 720 * 4 or len(reference) != len(native) or
                hashlib.sha256(native).hexdigest() != source["runs"][-1]["hashes"][label]):
            raise ValueError(f"Invalid playback capture {driver} {preset} {label}")
        stats = dict(backend="EEVEE", version=result["engine"], size=[1280, 720], samples=1,
                     changed=result["changed"], maxCode=result["maxCode"])
        yield dict(scene="playback-" + driver, preset=preset, label=label, stats=stats,
                   native=base64.b64encode(zlib.compress(native, 6)).decode("ascii"),
                   reference=base64.b64encode(zlib.compress(reference, 6)).decode("ascii"))


def read_timings(root, path, device):
    """Merge only compatible runs, retaining individual histories and cold-start measurements."""
    more = sorted((root / "repeat").glob(f"*/{device}/timing.json"),
                  key=lambda item: int(item.parents[1].name))
    runs = []
    keys = ("driver", "displacement", "vectorDisplacement", "tangent", "namedAttribute", "randomized",
            "holdout", "toon", "sheen", "glass", "glassShared", "adjustment", "imageSignal", "imageUv",
            "imageLit", "imageLitSpheres", "viewSampling", "wireframe",
            "worldOutput", "falloff", "ies", "world", "fractal", "cellular", "fabric", "spectral",
            "bump", "angular", "program", "warmup", "frames")
    for source in [path, *more]:
        run = load(source)
        # Older captures predate the dependent UV and illuminated programs.
        run.setdefault("imageUv", False)
        run.setdefault("imageLit", False)
        run.setdefault("imageLitSpheres", False)
        if (run["imageUv"] != device.startswith("image-uv-") or
                run["imageLit"] != device.startswith("image-lit-") or
                (run["imageLit"] and run.get("imageSignal"))):
            raise ValueError(f"Image workload differs from its label in {source}")
        times = run["history"]
        if len(times) != run["frames"] or not times or not all(math.isfinite(t) and t > 0 for t in times):
            raise ValueError(f"Incomplete timing data {source}")
        if runs and any(run.get(key) != runs[0].get(key) for key in keys):
            raise ValueError(f"Incompatible timing data {source}")
        runs.append(run)
    if len(runs) == 1:
        return runs[0]
    history = [t for run in runs for t in run["history"]]
    count = len(history)
    edits = [value for run in runs for value in run.get("graphHistoryUs", [])]
    if edits and any(len(run.get("graphHistoryUs", [])) != run["frames"] for run in runs):
        raise ValueError(f"Incomplete graph timing data for {device}")
    return dict(runs[0], runs=runs, history=history, graphHistoryUs=edits, frames=count,
                fps=1000 * count / sum(history), median=statistics.median(history),
                p95=sorted(history)[math.ceil(0.95 * count) - 1], max=max(history),
                missed=sum(t > 1000 / 60 for t in history),
                forwardRebuilds=sum(run["forwardRebuilds"] for run in runs),
                graphP95Us=(sorted(edits)[math.ceil(0.95 * count) - 1] if edits else
                            max(run["graphP95Us"] for run in runs)))


def path_timings(directory, stats):
    """Pool matched warm runs without replacing individual controls or their reference frames."""
    more = sorted((directory.parent / "repeat").glob(f"*/{directory.name}/metrics.json"),
                  key=lambda item: int(item.parents[1].name))
    if not more:
        return None
    fields = ("backend", "version", "device", "size", "samples", "bounces")
    measured = ("device", "gpuIntegration", "paths", "independentPrograms")
    first = stats["nativeMeasurements"]
    runs = []
    for index, path in enumerate([directory / "metrics.json", *more], 1):
        if index > 1 and path.parents[1].name != str(index):
            raise ValueError(f"Out-of-order path repeat at {path}")
        item = load(path)
        recording = item["nativeMeasurements"]
        if (any(item[key] != stats[key] for key in fields) or
                any(recording.get(key) != first.get(key) for key in measured)):
            raise ValueError(f"Path device or settings changed at {path}")
        if index > 1:
            for asset in ("scene.json", "scene.bin", "native.bin"):
                if (directory / asset).read_bytes() != path.with_name(asset).read_bytes():
                    raise ValueError(f"Path repeat changed {asset} at {path}")
        native, cycles = recording["trials"], item["trials"]
        if (len(native) != 5 or len(cycles) != len(native) or
                any(not math.isfinite(t) or t <= 0 for t in native + cycles) or
                statistics.median(native) != recording["median"] or item["native"] != recording["median"] or
                statistics.median(cycles) != item["cycles"]):
            raise ValueError(f"Invalid path timings at {path}")
        runs.append(dict(native=native, cycles=cycles, speedup=item["cycles"] / item["native"],
                         mae=item["mae"], rmse=item["rmse"], maximum=item["max"]))
    native = statistics.median(t for run in runs for t in run["native"])
    cycles = statistics.median(t for run in runs for t in run["cycles"])
    return dict(runs=runs, frames=sum(len(run["native"]) for run in runs),
                native=native, cycles=cycles, speedup=cycles / native)


def world_baseline(path, frame, current):
    """Compare prior mirror results only for identical Cycles reference frames."""
    previous = load(path)
    tiles = previous["tiles"]
    count = len(tiles)
    if (not count or count > len(current["tiles"]) or
            any(previous[key] != current[key] for key in
                ("version", "engine", "threshold", "samples", "bounces", "tileSize"))):
        raise ValueError(f"Incompatible world baseline {path}")
    before = path.with_name("frame.bin").read_bytes()
    if len(before) != count * current["tileSize"] ** 2 * 16 or not frame.read_bytes().startswith(before):
        raise ValueError(f"World reference pixels changed for {path}")
    pairs = []
    for old, new in zip(tiles, current["tiles"]):
        if any(old[key] != new[key] for key in ("node", "socket", "point", "x", "y")):
            raise ValueError(f"World probes changed for {path}")
        if old["socket"] == "reflection":
            pairs.append((old, new))
    if not pairs:
        raise ValueError(f"No mirror probes in {path}")
    return dict(frames=len(pairs),
                originalPassed=sum(old["passed"] for old, _ in pairs),
                currentPassed=sum(new["passed"] for _, new in pairs),
                originalMax=max(old["maximum"] for old, _ in pairs),
                currentMax=max(new["maximum"] for _, new in pairs))


def material_baseline(path, audit):
    """Accept a previous run only when the scene and Blender pixels are identical."""
    previous = load(path)
    required = ("version", "engine", "threshold", "samples", "bounces", "tileSize")
    optional = ("encoding", "highQualityNormals", "linearReadback")
    if (any(previous[key] != audit[key] for key in required) or
            any(previous.get(key) != audit.get(key) for key in optional)):
        raise ValueError(f"Incompatible material reference at {path}")
    current = path.parents[2] / path.parent.name
    for asset in ("scene.json", "scene.bin", "frame.bin"):
        if (path.parent / asset).read_bytes() != (current / asset).read_bytes():
            raise ValueError(f"Material reference changed in {asset} at {path}")
    tiles = previous["tiles"]
    if len(tiles) != len(audit["tiles"]) or any(
            old[key] != new[key] for old, new in zip(tiles, audit["tiles"])
            for key in ("node", "socket", "point", "x", "y")):
        raise ValueError(f"Material tile layout changed at {path}")
    return dict(samples=len(tiles), passed=sum(t["passed"] for t in tiles),
                failedPixels=sum(t["failedPixels"] for t in tiles),
                max=max(t["maximum"] for t in tiles))


def volume_capture(path, audit):
    """Pair the exact linear frame used for scoring with both Blender controls."""
    tiles = audit["tiles"]
    size = audit["tileSize"]
    glass = tiles[0]["node"] == "volumeGlass"
    prefix = "audit-volume-glass-" if glass else "audit-volume-"
    realtime = audit["engine"] == "EEVEE"
    if (len(tiles) != 64 or size != 8 or not path.parent.name.startswith(prefix)
            or realtime != ("highQuality" in audit) or realtime != ("forward" in audit)
            or audit["bounces"] != (2 if glass else 0)
            or any(tile["node"] != tiles[0]["node"] or tile["x"] != i % 16 * size
                   or tile["y"] != i // 16 * size for i, tile in enumerate(tiles))):
        raise ValueError(f"Unexpected volume atlas at {path}")
    count = len(tiles) * size ** 2
    source = "linear.bin" if audit.get("linearReadback") else "native.bin"
    frames = [source, "frame.bin"]
    if realtime:
        frames.append("high-quality.bin")
    audit["frames"] = [encode(path.with_name(name), count) for name in frames]
    audit["backend"] = path.parent.name.removeprefix(prefix)
    return audit


def angular_capture(root, audit, count):
    """Attach each distinct wiring and the original layers used for the lighting controls."""
    scene = load(root / "scene.json")
    tiles = audit["tiles"]
    family = tiles[0]["node"]
    photometry = family == "iesDirection"
    if photometry and audit["engine"] == "Cycles":
        replay = audit.get("traceReplay")
        if replay is not None and (replay["edits"] != 4 or not replay["packedMatch"]
                                   or replay["bindlessImages"] < 0):
            raise ValueError(f"Invalid path texture replay in {root}")
    backlit = tiles[0].get("backlit", False)
    size = audit["tileSize"]
    if (len(tiles) != 64 or len(scene["materials"]) != 64 or scene["size"] != [16 * size, 4 * size]
            or len(scene["lights"]) != (0 if photometry else 2 if backlit else 1)):
        raise ValueError(f"Unexpected {family} grid in {root}")
    graphs = {}
    for index, (tile, material) in enumerate(zip(tiles, scene["materials"])):
        graph = scene["graphs"][material["graph"]]
        y, x = divmod(index, 16)
        if (tile.get("backlit", False) != backlit or tile["node"] != family
                or (tile["x"], tile["y"]) != (x * size, y * size)
                or graphs.setdefault(tile["socket"], graph) != graph):
            raise ValueError(f"{family} graph changed across poses in {root}")
    audit["angularGraphs"] = graphs
    audit["signalImages"] = scene["images"]
    if audit.get("linearControl"):
        audit["linearFrame"] = encode(root / "linear.bin", count)
    if photometry and audit["engine"] == "EEVEE":
        audit["photometryFrame"] = encode(root / "photometry.bin", count)
        for key in (["photometry", "linearPhotometry"] if audit.get("linearControl") else ["photometry"]):
            errors = [tile[key + "Maximum"] for tile in tiles]
            stats = audit[key + "Control"]
            if stats["passed"] != errors.count(0) or not math.isclose(stats["maximum"], max(errors)):
                raise ValueError(f"Inconsistent {key} comparison in {root}")
    if backlit and audit["engine"] == "Cycles":
        if audit["isolatedSuns"] != 2:
            raise ValueError(f"Missing single-light control in {root}")
        for stage in ("combined", "isolated", "unshadowed"):
            errors = [tile[stage + "Maximum"] for tile in tiles]
            stats = audit[stage + "Lights"]
            if (stats["passed"] != sum(e <= audit["threshold"] for e in errors)
                    or not math.isclose(stats["maximum"], max(errors))):
                raise ValueError(f"Inconsistent {stage} comparison in {root}")
        audit["sunFrames"] = {
            name: [encode(root / f"{prefix}-{i}.bin", count) for i in range(2)]
            for name, prefix in (("native", "native-sun"), ("isolated", "sun"), ("unshadowed", "unshadowed"))
        }


def collect(root):
    """Read actual captures and timing series. A timing-only run does not imply pixel parity."""
    payload = {"frames": [], "live": {}, "audits": {}}
    if (root / "curve-table-results.json").is_file():
        tables = load(root / "curve-table-results.json")
        if (tables["samples"] != tables["curves"] * 257 or tables["curves"] <= 0
                or not 0 <= tables["differentHalfSamples"] <= tables["samples"]
                or not all(math.isfinite(tables[k]) and tables[k] >= 0
                           for k in ("forwardMaximum", "traceMaximum"))):
            raise ValueError("Incomplete Blender curve table comparison")
        payload["curveTables"] = tables
    if (root / "volume-playback.json").is_file():
        payload["volumePlayback"] = load(root / "volume-playback.json")
    if (root / "webgpu-shadows.json").is_file():
        payload["webgpuShadows"] = load(root / "webgpu-shadows.json")
    if (root / "study.json").exists():
        payload["study"] = load(root / "study.json")
        if (root / "eevee.json").exists():
            payload["playbackEevee"] = load(root / "eevee.json")
            payload["frames"].extend(playback_frames(root, payload["study"], payload["playbackEevee"]))
    if (root / "shared-signals.json").is_file():
        signals = load(root / "shared-signals.json")
        counts = ("graphs", "rows", "sharedRows", "reads", "sharedReads")
        if (any(type(signals.get(key)) is not int or signals[key] <= 0 for key in counts)
                or signals["rows"] <= signals["sharedRows"] or signals["reads"] <= signals["sharedReads"]
                or signals["sharedReads"] != 2 * signals["graphs"]):
            raise ValueError("Inconsistent instruction counts for shared texture lookups")
        path_counts = ("pathRows", "pathSharedRows", "pathReads", "pathSharedReads")
        if any(key in signals for key in path_counts):
            if (any(type(signals.get(key)) is not int or signals[key] <= 0 for key in path_counts)
                    or signals["pathRows"] <= signals["pathSharedRows"]
                    or signals["pathReads"] <= signals["pathSharedReads"]
                    or signals["pathSharedReads"] != 2 * signals["graphs"]):
                raise ValueError("Inconsistent instruction counts for path texture lookups")
        payload["signals"] = signals
    if (root / "realtime-cache.json").exists():
        payload["cache"] = load(root / "realtime-cache.json")
    if (root / "closure-playback.json").exists():
        payload["playback"] = load(root / "closure-playback.json")
    for path in sorted(root.glob("live-*/timing.json")):
        device = path.parent.name.removeprefix("live-")
        timing = read_timings(root, path, device)
        control = root / "control" / path.relative_to(root)
        workloads = ("glass", "glassShared", "adjustment", "imageSignal", "imageUv",
                     "imageLit", "imageLitSpheres")
        if any(timing.get(kind) for kind in workloads) and control.is_file():
            baseline = read_timings(root / "control", control, device)
            if any(timing.get(key) != baseline.get(key) for key in ("driver", *workloads, "warmup", "frames")):
                raise ValueError(f"Incompatible material playback control for {device}")
            timing["control"] = {key: baseline[key] for key in
                                 ("fps", "p95", "graphP95Us", "forwardRebuilds")}
            if baseline.get("curveLookup"):
                timing["control"]["curveLookup"] = baseline["curveLookup"]
            if baseline.get("viewSampling"):
                timing["control"]["viewSampling"] = baseline["viewSampling"]
        payload["live"][device] = timing
    payload["captureErrors"] = {
        path.parent.name.removeprefix("audit-"): load(path)
        for path in sorted(root.glob("audit-*/capture-error.json"))
    }
    for path in sorted(root.glob("audit-*/results.json")):
        audit = load(path)
        node = audit["tiles"][0]["node"]
        if node in ("volumeAbsorption", "volumeGlass"):
            payload.setdefault("volumes", []).append(volume_capture(path, audit))
            continue
        image = node in ("imageSignal", "imageLit")
        if image:
            # The same seed selects different wiring in each image workload.
            audit["imageLit"] = node == "imageLit"
            audit["imageUv"] = path.parent.name.startswith("audit-image-uv-")
            prefix = "lit-" if audit["imageLit"] else "lookup-" if audit["imageUv"] else "image-"
            if (audit["imageLit"] != path.parent.name.startswith("audit-image-lit-") or
                    not all(t["node"] == node and t["socket"].startswith(prefix) for t in audit["tiles"])):
                raise ValueError(f"Unexpected image program in {path}")
        if ((audit.get("alphaMode") and node == "holdout") or
                ((image or node in ("glass", "glassMix", "colorProgram", "curveProgram", "curveHandleProgram", "transmissionWidth", "iesDirection"))
                 and audit.get("programs"))):
            count = len(audit["tiles"]) * audit["tileSize"] ** 2
            audit["matteFrames"] = [encode(path.with_name(name), count)
                                    for name in ("native.bin", "frame.bin")]
            if (image or node in ("colorProgram", "curveProgram", "curveHandleProgram")) and audit.get("linearReadback"):
                audit["linearFrame"] = encode(path.with_name("linear.bin"), count)
            if node in ("transmissionWidth", "iesDirection"):
                angular_capture(path.parent, audit, count)
            if audit.get("uvShadowlessControl"):
                if not audit.get("lookupControl") or not audit.get("imageLit") or audit["engine"] != "Cycles":
                    raise ValueError(f"Unexpected lit texture replay at {path}")
                audit["litReferences"] = {}
                for stage in ("direct", "faceNormal", "shadowless", "uvShadowless"):
                    stats = audit[f"{stage}Control"]
                    errors = [t[f"{stage}Maximum"] for t in audit["tiles"]]
                    if (stats["passed"] != sum(e <= audit["threshold"] for e in errors)
                            or not math.isclose(stats["maximum"], max(errors))):
                        raise ValueError(f"Inconsistent {stage} replay at {path}")
                    audit["litReferences"][stage] = encode(path.with_name(f"{stage}.bin"), count)
            if audit.get("lookupControl"):
                # All diagnostic frames use the original grid and camera.
                # Reuse the primary native stream for the face-normal control.
                audit["lookupFrames"] = {
                    stage: [encode(path.with_name(f"{stage}-{source}.bin"), count)
                            for source in ("native", "reference")]
                    for stage in ("first", "second")
                }
                audit["faceReference"] = encode(path.with_name("geometric.bin"), count)
        if image or (node == "glass" and audit["engine"] == "EEVEE"):
            previous = root / "before" / path.parent.name / "results.json"
            if previous.is_file():
                key = "imageBefore" if image else "glassBefore"
                audit[key] = material_baseline(previous, audit)
        if (image or node in ("random", "colorProgram", "curveProgram", "curveHandleProgram", "scatter", "glassMix")) and path.with_name("scene.json").exists():
            # Share a single copy across the poses, reference precisions and device captures.
            scene = load(path.parent / "scene.json")
            if image:
                audit["signalImages"] = scene["images"]
            graphs = payload.setdefault("randomGraphs", {})
            if len(audit["tiles"]) != len(scene["materials"]):
                raise ValueError(f"Missing random graph materials in {path}")
            for tile, material in zip(audit["tiles"], scene["materials"]):
                graph = scene["graphs"][material["graph"]]
                if graphs.setdefault(tile["socket"], graph) != graph:
                    raise ValueError(f"Different wiring for {tile['socket']} in {path}")
        if audit["engine"] == "Cycles" and audit["tiles"][0]["node"] == "meshAttributes":
            integral = runpy.run_path(str(Path(__file__).with_name("mesh-integral.py")))
            audit.update(integral["mesh_integral"](path.parent, audit))
        if audit["tiles"][0]["node"] == "outputWorld":
            baseline = root / "before" / path.parent.name / "results.json"
            if baseline.is_file():
                audit["mirrorBaseline"] = world_baseline(baseline, path.with_name("frame.bin"), audit)
        variance = path.with_name("closure-convergence.json")
        if variance.exists():
            study = load(variance)
            if (audit["engine"] != "Cycles" or "directControl" not in audit
                    or study["version"] != audit["version"] or study["strictReference"] != audit["summary"]
                    or len(set(study["seeds"])) != 4 or not study["samples"]
                    or study["samples"][0]["spp"] != audit["samples"]):
                raise ValueError(f"Unrelated closure study {variance}")
            audit["variance"] = study
        convergence = path.with_name("mix-convergence.json")
        if convergence.exists() and audit["engine"] == "EEVEE":
            study = load(convergence)
            if study["version"] != audit["version"] or audit["samples"] != 1:
                raise ValueError(f"Unrelated mixing study {convergence}")
            family = "closure" if audit["tiles"][0]["node"] == "closure" else "mixSurface"
            original = [t for t in audit["tiles"] if t["node"] == family]
            first = study["samples"][0]
            if (first["spp"] != 1 or not original or len(first["patches"]) != len(original)
                    or study.get("encoding", "linear") != audit.get("encoding", "linear")
                    or abs(first["maximum"] - max(t["maximum"] for t in original)) > 1e-6):
                raise ValueError(f"Inconsistent mixing baseline {convergence}")
            audit["convergence"] = study["samples"]
        payload["audits"][path.parent.name.removeprefix("audit-")] = audit
    for path in sorted(root.glob("*/metrics.json")):
        directory = path.parent
        stats = load(path)
        width, height = stats["size"]
        if not (width > 0 and height > 0):
            raise ValueError(f"Invalid image dimensions {path}")
        frame = {
            "scene": directory.name.removeprefix("reference-"),
            "stats": stats,
            "native": encode(directory / ("linear.bin" if stats.get("linearReadback") else "native.bin"),
                             width * height),
            "reference": encode(directory / "frame.bin", width * height),
        }
        if "nativeMeasurements" in stats:
            repeats = path_timings(directory, stats)
            if repeats:
                frame["pathTimings"] = repeats
        if "quality" in stats:
            # Group views of one camera and scene under the same high-sample image.
            folder = root / "quality"
            packet = load(directory / "scene.json")
            quality = stats["quality"]
            if (quality["samples"] <= quality["extraSamples"]
                    or quality["extraSamples"] <= stats["samples"]
                    or load(folder / "scene.json") != dict(packet, samples=quality["samples"],
                                                           seed=quality["seed"])
                    or (directory / "scene.bin").read_bytes() != (folder / "scene.bin").read_bytes()):
                raise ValueError(f"Unmatched quality control {path}")
            key = hashlib.sha256((folder / "frame.bin").read_bytes()).hexdigest()
            controls = payload.setdefault("qualityFrames", {})
            if key not in controls:
                controls[key] = encode(folder / "frame.bin", width * height)
            frame["qualityKey"] = key
            frame["extra"] = encode(directory / "extra/native.bin", width * height)
        if "cyclesVolume" in stats:
            control = stats["cyclesVolume"]
            if (not frame["scene"].startswith("live-volume-") or stats["backend"] != "EEVEE"
                    or control["samples"] != 128 or stats["size"] != [1280, 720]
                    or control["bounces"] != stats["bounces"]):
                raise ValueError(f"Invalid volume reference at {path}")
            family = "volume-glass" if frame["scene"].startswith("live-volume-glass-") else "volume"
            comparisons = payload.setdefault("volumeReferences", {})
            if family not in comparisons:
                comparisons[family] = encode(root / f"{family}-cycles/frame.bin", width * height)
            frame["volumeFamily"] = family
        if "cyclesLighting" in stats:
            if ("screenControl" not in stats or stats["size"] != [1280, 720] or
                    stats["cyclesLighting"]["samples"] != 128):
                raise ValueError(f"Invalid shared lighting reference at {path}")
            if "lighting" not in payload:
                payload["lighting"] = encode(root / "lit-lighting/frame.bin", width * height)
        if "screenControl" in stats:
            control = stats["screenControl"]
            if (stats["backend"] != "EEVEE" or "iesBaked" in stats or
                    any(not 0 <= control[field] <= width * height
                        for field in ("nativeChanged", "eeveeChanged"))):
                raise ValueError(f"Invalid screen-lighting control at {path}")
            if control["nativeChanged"]:
                frame["screenOff"] = encode(directory / "screen-off.bin", width * height)
            if control["eeveeChanged"]:
                frame["rayOff"] = encode(directory / "ray-off.bin", width * height)
        if "iesBaked" in stats:
            if stats["backend"] != "EEVEE" or stats["iesBaked"]["peak"] <= 1:
                raise ValueError(f"Invalid IES bake evidence in {path}")
            frame["iesBaked"] = encode(directory / "ies-baked.bin", width * height)
        payload["frames"].append(frame)
    if (root / "operators.json").exists():
        checks = load(root / "operators.json")
        if checks["passed"] != sum(sample["passed"] for sample in checks["cases"]):
            raise ValueError("Operator count differs from recorded cases")
        payload["operators"] = checks
    textures = root / "textures.jsonl"
    if textures.is_file():
        rows = [json.loads(line) for line in textures.read_text(encoding="utf-8").splitlines()]
        for row in rows:
            expected = row["images"] if row["images"] <= row["limit"] else 0
            if row["images"] <= 0 or row["indexed"] != expected or not 0 <= row["maximum"] <= 1e-6:
                raise ValueError(f"Inconsistent texture results for {row['backend']}")
        payload["textures"] = rows
    if not any(payload.values()):
        raise ValueError("No completed benchmarks or node audits")
    if (root / "inventory.json").exists():
        inventory = load(root / "inventory.json")
        payload["missing"] = inventory["unmapped"]
        payload["translatorMissing"] = inventory.get("cyclesUnmapped")
        payload["translatorCount"] = len(inventory.get("cyclesNamedTypes", []))
    return payload


def playback_baseline(current, previous):
    """Only compare timings with the same device, settings and stable image hashes."""
    rows = {(row["backend"], row["preset"]): row for row in current}
    keys = ("driver", "msaa", "transfer", "frames")
    matched = set()
    for old in previous:
        key = old["backend"], old["preset"]
        new = rows.get(key)
        if not new or not new["runs"] or key in matched or any(old[k] != new[k] for k in keys):
            raise ValueError(f"Unrelated playback baseline for {key}")
        hashes = new["runs"][-1]["hashes"]
        for item in (old, new):
            if not item["runs"] or any(run["hashes"] != hashes for run in item["runs"]):
                raise ValueError(f"Playback images changed for {key}")
        matched.add(key)
    if not matched or len(rows) != len(current):
        raise ValueError("Missing or ambiguous playback study")
    return previous


def main():
    """Write an independent document without external data or scripts."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--baseline", type=Path, help="Earlier playback study.json on the same devices")
    args = parser.parse_args()
    if args.output.suffix.lower() != ".html":
        parser.error("Expected an .html destination")
    source = Path(__file__).with_name("report.html").read_text(encoding="utf-8")
    payload = collect(args.directory)
    if args.baseline:
        payload["baseline"] = playback_baseline(payload.get("study", []), load(args.baseline))
    data = json.dumps(payload, allow_nan=False, separators=(",", ":"))
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(source.replace("__PAYLOAD__", data.replace("<", r"\u003c")),
                           encoding="utf-8")


if __name__ == "__main__":
    main()
