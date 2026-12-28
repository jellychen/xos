"""Run the ten-setting font sweep inside a disposable benchmark/run-clean.py build."""

from __future__ import annotations

import argparse
from concurrent.futures import ThreadPoolExecutor, as_completed
import os
from pathlib import Path
import re
import subprocess
import time


def run_batch(binary: Path, font: Path, text: str, mode: str) -> tuple[int, int, int]:
    """Check one disjoint range and verify the process reported every requested case."""
    result = subprocess.run(
        [binary, font, text, mode], capture_output=True, text=True, timeout=900
    )
    for line in result.stderr.splitlines():
        print(font.name, line, flush=True)
    match = re.fullmatch(r"(\d+) tested, (\d+) failed, (\d+) triangles", result.stdout.strip())
    if not match:
        raise RuntimeError(f"{font} {mode} {text[0]}..{text[-1]} exited {result.returncode}")
    tested, failed, triangles = map(int, match.groups())
    expected = 10 if mode == "--run-10x" else 10 * len(text)
    if tested != expected or result.returncode != int(failed > 0):
        raise RuntimeError(f"Incomplete sweep of {font} {text[0]}..{text[-1]}")
    return tested, failed, triangles


def main() -> int:
    """Build once and distribute batches across independent processes with bounded concurrency."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--scope", choices=["all", "runs", "glyphs", "regression"], default="all")
    parser.add_argument("--jobs", type=int, default=min(8, os.cpu_count() or 1))
    parser.add_argument(
        "--cjk",
        type=Path,
        nargs="+",
        default=[
            Path("/System/Library/Fonts/STHeiti Medium.ttc"),
            Path("/System/Library/Fonts/Hiragino Sans GB.ttc"),
        ],
    )
    args = parser.parse_args()
    if args.jobs <= 0:
        parser.error("--jobs must be positive")
    if "NXR_TEST_RUN_DIR" not in os.environ:
        parser.error(
            "Use python3 benchmark/run-clean.py --font_only=y -- python3 benchmark/font/stress.py"
        )
    latin = Path("benchmark/ui/samples/design/dashboard/assets/Inter-Regular.ttf")
    for font in [latin, *args.cjk]:
        if not font.is_file():
            parser.error(f"Missing font {font}. Supply local collection paths with --cjk.")
    subprocess.run(["xmake", "test"], check=True)
    build = Path(os.environ["NXR_TEST_RUN_DIR"]) / "build"
    name = "font_tests.exe" if os.name == "nt" else "font_tests"
    (binary,) = (p for p in build.rglob(name) if p.is_file())

    if args.scope == "regression":
        # Replay the first cap and rim failures individually and in one shared domain.
        samples = "墸盉秀莤集驤沍耊鵍亂兔净勷唠唤坲嘛嚉嚥堟"
        batches = [(font, samples, "--stress-10x") for font in args.cjk]
        runs = [(font, samples * 7, "--run-10x") for font in args.cjk]
    else:
        # Keep the original ASCII and CJK coverage, including U+9FA5.
        ascii_text = "".join(map(chr, range(33, 127)))
        ideographs = "".join(map(chr, range(0x4E00, 0x9FA6)))
        batches = [(latin, ascii_text, "--stress-10x")]
        for start in range(0, len(ideographs), 256):
            for font in args.cjk:
                batches.append((font, ideographs[start : start + 256], "--stress-10x"))

        # An entire run exercises interactions across glyphs in the same planar union.
        long_text = "".join(ideographs[i * 149] for i in range(140))
        runs = [(latin, (ascii_text * 2)[:140], "--run-10x")]
        runs.extend((font, long_text, "--run-10x") for font in args.cjk)

    failures = 0
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        for scope, inputs in [("runs", runs), ("glyphs", batches)]:
            if args.scope not in ("all", "regression", scope):
                continue
            label = "140-character runs" if scope == "runs" else "individual glyphs"
            start_time = time.monotonic()
            tested = failed = triangles = 0
            pending = [pool.submit(run_batch, binary, *batch) for batch in inputs]
            for index, future in enumerate(as_completed(pending), 1):
                count, errors, faces = future.result()
                tested += count
                failed += errors
                triangles += faces
                if index % 8 == 0 or index == len(pending):
                    elapsed = time.monotonic() - start_time
                    print(
                        f"{label} {index}/{len(pending)} batches, {tested} tested, "
                        f"{failed} failed, {triangles} triangles, {elapsed:.1f}s",
                        flush=True,
                    )
            failures += failed
    return int(failures != 0)


if __name__ == "__main__":
    raise SystemExit(main())
