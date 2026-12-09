"""Build, relocate and exercise the XCOM SDK outside the source tree."""

from __future__ import annotations

import json
import os
from pathlib import Path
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
        timeout=90,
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
    repository = Path(__file__).resolve().parents[2]
    scratch = Path(os.environ["NXR_TEST_RUN_DIR"])
    sdk = scratch / "original SDK"
    run(["xmake", "build", "xcom", "xcom_idl", "xcom_inspect"],
        directory=repository, environment=dict(os.environ))
    run(
        ["xmake", "install", "-y", "-o", sdk, "xcom", "xcom_sdk", "dll", "xcom_idl", "xcom_inspect"],
        directory=repository,
        environment=dict(os.environ),
    )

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
    assert first["iid"] != second["iid"] and uuid.UUID(first["iid"]).version == 4
    before = (project / "plugin.cc").read_bytes()
    refusal = run([idl, "init", project], directory=scratch, environment=environment, expected=1)
    assert "already exists" in refusal and (project / "plugin.cc").read_bytes() == before
    run([idl, "generate", project / "counter.xcom", "--check"], directory=scratch, environment=environment)
    first_run = run(["xmake", "run", "-P", ".", "host"], directory=project, environment=environment)
    assert "XCOM counter value: 3" in first_run, first_run

    # Project generation stores a default prefix, while the configure option supports relocation.
    moved = scratch / "SDK after project generation"
    relocated.rename(moved)
    run(
        ["xmake", "f", "-P", ".", "-y", f"--xcom_sdk={moved}"],
        directory=project,
        environment=environment,
    )
    result = run(["xmake", "run", "-P", ".", "host"], directory=project, environment=environment)
    assert "XCOM counter value: 3" in result, result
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
    run(
        ["cmake", "-S", project, "-B", cmake_build, "-DCMAKE_BUILD_TYPE=Release", f"-DCMAKE_PREFIX_PATH={moved}"],
        directory=scratch,
        environment=environment,
    )
    run(["cmake", "--build", cmake_build, "--config", "Release"], directory=scratch, environment=environment)
    run(["ctest", "--test-dir", cmake_build, "-C", "Release", "--output-on-failure"],
        directory=scratch, environment=environment)
    cmake_host = next(path for path in cmake_build.rglob(f"host{extension}") if path.is_file())
    cross_build = run([cmake_host, image], directory=scratch, environment=environment)
    assert "XCOM counter value: 3" in cross_build, cross_build
    print("Relocated SDK, xmake and CMake host/plugin builds, and CMake hosting the xmake plugin passed.")


if __name__ == "__main__":
    main()
