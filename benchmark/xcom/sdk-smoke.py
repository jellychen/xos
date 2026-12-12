"""Build, relocate and exercise the XCOM SDK outside the source tree."""

from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import uuid


def run(
    command: list[str | Path],
    *,
    directory: Path,
    environment: dict[str, str],
    expected: int = 0,
) -> str:
    """Run a bounded command and return its combined output."""
    result = subprocess.run(
        [str(argument) for argument in command],
        cwd=directory,
        env=environment,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        encoding="utf-8",
        errors="replace",
        timeout=300,
        check=False,
    )
    if result.returncode != expected:
        tail = "\n".join(result.stdout.splitlines()[-24:])
        raise RuntimeError(
            f"{command[0]} exited with {result.returncode}, expected {expected}\n{tail}"
        )
    return result.stdout


def main() -> None:
    """Validate the installed package using two independent scaffolded projects."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sdk", type=Path, help="Test a copy of an already installed SDK")
    parser.add_argument("--linked-only", action="store_true", help="Expect a build without a native loader")
    args = parser.parse_args()
    repository = Path(__file__).resolve().parents[2]
    scratch = Path(os.environ["NXR_TEST_RUN_DIR"])
    sdk = scratch / "original SDK"
    if args.sdk:
        shutil.copytree(args.sdk, sdk)
    else:
        run(["xmake", "build", "-j", "2", "xcom", "xcom_idl", "xcom_inspect"],
            directory=repository, environment=dict(os.environ))
        run(
            ["xmake", "install", "-y", "-o", sdk, "xcom", "xcom_sdk", "dll", "xcom_idl", "xcom_inspect"],
            directory=repository,
            environment=dict(os.environ),
        )

    capability = (sdk / "share/xcom/loader.lua").read_text(encoding="utf-8").strip()
    assert capability == f"XCOM_HAS_NATIVE_LOADER = {int(not args.linked_only)}", capability
    relocated = scratch / "relocated SDK 测试"
    sdk.rename(relocated)
    environment = dict(os.environ)
    environment.pop("XCOM_SDK", None)
    environment["XMAKE_CONFIGDIR"] = str(scratch / "consumer-config")
    environment["PATH"] = str(relocated / "bin") + os.pathsep + environment.get("PATH", "")
    extension = ".exe" if os.name == "nt" else ""
    idl = relocated / "bin" / f"xcom_idl{extension}"
    inspect = relocated / "bin" / f"xcom_inspect{extension}"

    project = scratch / "external starter"
    other = scratch / "another starter"
    from_path = idl if os.name == "nt" else "xcom_idl"
    run([from_path, "init", project], directory=scratch, environment=environment)
    run([idl, "init", other, "--sdk", relocated], directory=scratch, environment=environment)
    first = json.loads((project / "counter.xcom").read_text(encoding="utf-8"))
    second = json.loads((other / "counter.xcom").read_text(encoding="utf-8"))
    assert first["namespace"] != second["namespace"]
    for folder, spec in ((project, first), (other, second)):
        entry = f"XCOM_STATIC_MODULE={spec['namespace']}Entry"
        for script in ("CMakeLists.txt", "xmake.lua"):
            assert entry in (folder / script).read_text(encoding="utf-8")
    assert first["iid"] != second["iid"] and uuid.UUID(first["iid"]).version == 4
    before = (project / "plugin.cc").read_bytes()
    refusal = run([idl, "init", project], directory=scratch, environment=environment, expected=1)
    assert "already exists" in refusal and (project / "plugin.cc").read_bytes() == before
    run([idl, "generate", project / "counter.xcom", "--check"], directory=scratch, environment=environment)

    # Fresh builds of either target must wait for the shared interface headers.
    (project / "counter.h").unlink()
    (project / "counter-abi.h").unlink()
    first_run = run(["xmake", "run", "-P", ".", "host"], directory=project, environment=environment)
    assert "XCOM counter value: 3" in first_run, first_run
    run([idl, "generate", project / "counter.xcom", "--check"], directory=scratch, environment=environment)

    # CMake discovers the SDK that initialized this project without any user settings.
    run(
        ["cmake", "-S", other, "-B", other / "out", "-DCMAKE_BUILD_TYPE=Release"],
        directory=scratch,
        environment=environment,
    )
    if args.linked_only:
        # The default mode in each consumer must follow the SDK, even on a desktop host.
        report = run([inspect, "missing-module"], directory=scratch, environment=environment, expected=1)
        assert "XCOM_UNSUPPORTED" in report, report
        run(["cmake", "--build", other / "out", "--config", "Release", "--parallel", "2"],
            directory=scratch, environment=environment)
        run(["ctest", "--test-dir", other / "out", "-C", "Release", "--output-on-failure"],
            directory=scratch, environment=environment)
        print("Linked-only SDK, automatic static registration and unsupported diagnostics passed.")
        return

    # Project generation stores a default prefix, while the configure option supports relocation.
    moved = scratch / "SDK after project generation"
    relocated.rename(moved)
    idl = moved / "bin" / idl.name
    first["iid"] = str(uuid.uuid4())
    (project / "counter.xcom").write_text(json.dumps(first), encoding="utf-8")
    run(
        ["xmake", "f", "-P", ".", "-y", f"--xcom_sdk={moved}"],
        directory=project,
        environment=environment,
    )
    result = run(["xmake", "run", "-P", ".", "host"], directory=project, environment=environment)
    assert "XCOM counter value: 3" in result, result
    run([idl, "generate", project / "counter.xcom", "--check"], directory=scratch, environment=environment)
    image = next(
        path for path in (project / "build").rglob("*")
        if path.is_file() and path.name in {"plugin.dll", "libplugin.dll", "libplugin.dylib", "libplugin.so"}
    )
    inspect = moved / "bin" / inspect.name
    report = json.loads(run([inspect, "--json", image], directory=scratch, environment=environment))
    assert report["abi_version"] == 1 and uuid.UUID(report["module_id"]).version == 4
    (entry,) = report["classes"]
    assert uuid.UUID(entry["cid"]).version == 4
    assert entry["contracts"] == [f"@xcom.starter/{report['module_id']}/counter;1"]

    cmake_build = project / "cmake-build"
    (project / "counter.h").unlink()
    (project / "counter-abi.h").unlink()
    run(
        ["cmake", "-S", project, "-B", cmake_build, "-DCMAKE_BUILD_TYPE=Release", f"-DCMAKE_PREFIX_PATH={moved}"],
        directory=scratch,
        environment=environment,
    )
    build = ["cmake", "--build", cmake_build, "--config", "Release", "--parallel", "4"]
    run(build, directory=scratch, environment=environment)
    run([idl, "generate", project / "counter.xcom", "--check"], directory=scratch, environment=environment)
    headers = [project / "counter.h", project / "counter-abi.h"]
    timestamps = [header.stat().st_mtime_ns for header in headers]
    run(build, directory=scratch, environment=environment)
    assert [header.stat().st_mtime_ns for header in headers] == timestamps
    run(["ctest", "--test-dir", cmake_build, "-C", "Release", "--output-on-failure"],
        directory=scratch, environment=environment)
    cmake_host = next(path for path in cmake_build.rglob(f"host{extension}") if path.is_file())
    cross_build = run([cmake_host, image], directory=scratch, environment=environment)
    assert "XCOM counter value: 3" in cross_build, cross_build
    cmake_image = next(path for path in cmake_build.rglob("*") if path.is_file() and
                       path.name in {"plugin.dll", "libplugin.dll", "libplugin.dylib", "libplugin.so"})
    xmake_host = image.with_name(f"host{extension}")
    reverse = run([xmake_host, cmake_image], directory=scratch, environment=environment)
    assert "XCOM counter value: 3" in reverse, reverse

    # Rebuild the very same sources without loading an image from disk.
    run(["xmake", "f", "-P", ".", "-y", "--xcom_static_plugin=y", f"--xcom_sdk={moved}"],
        directory=project, environment=environment)
    linked = run(["xmake", "run", "-P", ".", "host"], directory=project, environment=environment)
    assert "XCOM counter value: 3" in linked, linked
    assert "XCOM counter value: 3" in run([xmake_host], directory=scratch, environment=environment)
    run(["cmake", "-S", project, "-B", cmake_build, "-DXCOM_STATIC_PLUGIN=ON"],
        directory=scratch, environment=environment)
    run(build, directory=scratch, environment=environment)
    run(["ctest", "--test-dir", cmake_build, "-C", "Release", "--output-on-failure"],
        directory=scratch, environment=environment)
    print("Relocated SDK, generated interfaces, dynamic and linked xmake/CMake plugins passed.")


if __name__ == "__main__":
    main()
