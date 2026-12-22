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
    keys = ("driver", "displacement", "vectorDisplacement", "tangent", "namedAttribute", "toon", "wireframe", "worldOutput", "falloff", "ies", "world", "fractal", "cellular", "spectral", "bump", "angular", "program", "warmup", "frames")
    for source in [path, *more]:
        run = load(source)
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
                graphP95Us=max(run["graphP95Us"] for run in runs))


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


def collect(root):
    """Read actual captures and timing series. A timing-only run does not imply pixel parity."""
    payload = {"frames": [], "live": {}, "audits": {}}
    if (root / "webgpu-shadows.json").is_file():
        payload["webgpuShadows"] = load(root / "webgpu-shadows.json")
    if (root / "study.json").exists():
        payload["study"] = load(root / "study.json")
        if (root / "eevee.json").exists():
            payload["playbackEevee"] = load(root / "eevee.json")
            payload["frames"].extend(playback_frames(root, payload["study"], payload["playbackEevee"]))
    if (root / "realtime-cache.json").exists():
        payload["cache"] = load(root / "realtime-cache.json")
    if (root / "closure-playback.json").exists():
        payload["playback"] = load(root / "closure-playback.json")
    for path in sorted(root.glob("live-*/timing.json")):
        device = path.parent.name.removeprefix("live-")
        payload["live"][device] = read_timings(root, path, device)
    payload["captureErrors"] = {
        path.parent.name.removeprefix("audit-"): load(path)
        for path in sorted(root.glob("audit-*/capture-error.json"))
    }
    for path in sorted(root.glob("audit-*/results.json")):
        audit = load(path)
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
            "native": encode(directory / "native.bin", width * height),
            "reference": encode(directory / "frame.bin", width * height),
        }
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
