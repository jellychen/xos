"""Run startup checks and verify a disposable child's crash report."""

import os
from pathlib import Path
import subprocess
import sys
import time

root = Path(os.environ["NXR_TEST_RUN_DIR"])
subprocess.run(["xmake", "test"], check=True)
name = "crash-catcher-tests.exe" if os.name == "nt" else "crash-catcher-tests"
program = next(item for item in (root / "build").rglob(name) if item.is_file())
reports = root / "capture"
child = subprocess.run([program, "capture", reports], cwd=root, timeout=30)
if child.returncode in (0, 1):
    sys.exit("Child did not reach the crash trigger")

for attempt in range(100):
    if "--portable" in sys.argv:
        log = reports / "terminate.log"
        if log.exists() and log.read_text().strip() == "std::terminate":
            print("Verified C++ termination marker")
            break
    else:
        for dump in reports.rglob("*.dmp"):
            try:
                with dump.open("rb") as stream:
                    if stream.read(4) == b"MDMP" and dump.stat().st_size > 32:
                        print("Verified Crashpad minidump", dump.stat().st_size, "bytes")
                        sys.exit(0)
            except FileNotFoundError:
                continue
    time.sleep(0.1)
else:
    sys.exit("No valid crash report")
