"""Boot the remaining native interfaces after pruning individual runtime modules."""

import argparse
from pathlib import Path
import re
import runpy
import tempfile

from smoke import MINIOS, make


PROFILES = {
    "locale": ({"locale", "langinfo", "utf8"}, ("codec", "wide", "format", "scan")),
    "multibyte": ({"multibyte", "utf8"}, ("locale", "wide", "format", "scan")),
    "langinfo": ({"langinfo"}, ("codec", "wide", "utfout", "utfscan")),
    "wide": ({"wide"}, ("locale", "codec", "utfout", "utfscan")),
    "utf8": ({"utf8"}, ("locale", "codec", "wide", "format", "scan")),
}


STREAM_PROFILES = {
    "wide_io": ({"wide_io"}, ("memoryio", "streams", "utfscan")),
    "memstream": ({"memstream"}, ("wideio", "format")),
    "utf8": ({"utf8"}, ("wideio", "memoryio", "widemem")),
    "wide": ({"wide"}, ("wideio", "memoryio", "widemem")),
    "stdio": ({"stdio", "wide_io", "memstream", "scanf", "float_input", "tail", "printf"},
              ("codec", "wide")),
}


THREAD_PROFILES = {
    "c_threads": ({"c_threads"}, ("assertion", "keys", "sync")),
    "assertions": ({"assertions"}, ("cthread", "cwait", "tlocal")),
    "stdio": ({"stdio", "wide_io", "memstream", "scanf", "float_input", "tail", "printf"},
              ("cthread", "cwait", "tlocal", "assertion")),
}


def verify(root, arches, repeat, streams=False, threads=False):
    """Reuse one build tree to detect stale archives and dependency mistakes."""
    runner = runpy.run_path(str(Path(__file__).with_name("thread-life.py")))
    source = (MINIOS / "xmake.config.lua").read_text()
    config = root / "runtime.lua"
    profiles = STREAM_PROFILES if streams else PROFILES
    restored = "widemem" if streams else "utfscan"
    if threads:
        profiles = THREAD_PROFILES
        restored = "tlocal"
    for arch in arches:
        folder = root / arch
        base = (f"ARCH={arch}", f"BUILD={root}", "MEMORY=8M")
        defaults = set(make(*base, "list-modules", capture=True).split())
        settings = (*base, f"MODULE_CONFIG={config}")
        for option, (removed, programs) in profiles.items():
            changed, count = re.subn(rf"(\b{option}\s*=\s*)true", r"\1false", source)
            if count != 1:
                raise AssertionError(option)
            config.write_text(changed)
            active = set(make(*settings, "list-modules", capture=True).split())
            if defaults ^ active != removed or removed & active:
                raise AssertionError((arch, option, defaults ^ active))
            print(f"{arch} disable {option}, removed {sorted(removed)}", flush=True)
            paths = [str(folder / f"thread-{program}.elf") for program in programs]
            make(*settings, "all", "thread-header-check", *paths)
            for program in programs:
                launch = runner["prepare"](settings, folder, program, False)
                if not runner["check"](launch, arch, 1, program, False, repeat, False):
                    raise AssertionError((arch, option, program))
        config.write_text(source)
        make(*settings, "all", "thread-header-check", str(folder / f"thread-{restored}.elf"))
        launch = runner["prepare"](settings, folder, restored, False)
        if not runner["check"](launch, arch, 1, restored, False, repeat, False):
            raise AssertionError((arch, "restore", restored))
        print(arch, "runtime profiles and restoration PASS", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("arches", nargs="*")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--threads", action="store_true",
                      help="Verify C threads, assertions and operation without stdio")
    mode.add_argument("--streams", action="store_true",
                        help="Verify independently pruned byte, wide and memory streams")
    parser.add_argument("--repeat", type=int, default=1)
    args = parser.parse_args()
    if args.repeat < 1:
        parser.error("positive repetition count required")
    for target in args.arches or make("list-archs", capture=True).split():
        with tempfile.TemporaryDirectory(prefix="minios-locales-") as directory:
            verify(Path(directory).resolve(), [target], args.repeat, args.streams, args.threads)
