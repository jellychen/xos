"""Run the same playback and seek checks on each native desktop display."""

import argparse
import subprocess
import sys
from pathlib import Path


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("player", type=Path, help="Built ui_video_demo executable")
    parser.add_argument("clips", type=Path, nargs="+", help="Local clips with moving pictures")
    parser.add_argument("--av-tests", type=Path, help="Also compare seeks to a linear AV decode")
    parser.add_argument("--allow-gpu-copy", action="store_true",
                        help="Allow GPU-only interop copies while still forbidding CPU staging")
    display = parser.add_mutually_exclusive_group()
    display.add_argument("--x11", action="store_true")
    display.add_argument("--wayland", action="store_true")
    args = parser.parse_args()
    backend = ["--x11"] if args.x11 else ["--wayland"] if args.wayland else []
    strict = "--require-shared" if args.allow_gpu_copy else "--require-direct"
    cases = [
        ["--check", "--software", "--cpu"],
        ["--check", "--software"],
        ["--check", "--hardware", "--cpu"],
        [strict],
    ]
    failures = []
    player = args.player.resolve(strict=True)
    for clip in args.clips:
        path = clip.resolve(strict=True)
        commands = [[str(player), *backend, *case, str(path)] for case in cases]
        if args.av_tests:
            commands.insert(0, [str(args.av_tests.resolve(strict=True)), "--check-seeks", str(path)])
        for command in commands:
            label = " ".join([clip.name, *command[1:-1]])
            print(label, flush=True)
            try:
                subprocess.run(command, check=True, timeout=60)
            except (subprocess.SubprocessError, OSError) as error:
                failures.append(label)
                print(error, file=sys.stderr)
    if failures:
        print("Failed checks", *failures, sep="\n", file=sys.stderr)
        return 1
    print(f"Passed {len(args.clips)} clip(s) with {strict}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
