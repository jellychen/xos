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
        # xmake 3.0 accepts one target per invocation. The inspector builds the runtime and DLL.
        for target in ("xcom_idl", "xcom_inspect"):
            run(["xmake", "build", "-j", "2", target],
                directory=repository, environment=dict(os.environ))
        for target in ("xcom", "xcom_sdk", "dll", "xcom_idl", "xcom_inspect"):
            run(["xmake", "install", "-y", "-o", sdk, target],
                directory=repository, environment=dict(os.environ))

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
    extra = dict(first, name="Reader", iid=str(uuid.uuid4()),
                 methods=[{"name": "Read", "returns": "u32", "params": []}])
    (project / "reader.xcom").write_text(json.dumps(extra), encoding="utf-8")
    run([idl, "generate", project, "--check"], directory=scratch, environment=environment, expected=1)
    assert not (project / "reader.h").exists()
    (project / "counter.h").unlink()
    (project / "counter-abi.h").unlink()
    first_run = run(["xmake", "run", "-P", ".", "host"], directory=project, environment=environment)
    assert "XCOM counter value: 3" in first_run, first_run
    run([idl, "generate", project, "--check"], directory=scratch, environment=environment)
    assert (project / "reader.h").is_file() and (project / "reader-abi.h").is_file()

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
    # Exercise native command-line paths outside a single Windows ANSI code page.
    plugin_dir = scratch / "插件 테스트"
    plugin_dir.mkdir()
    copied_image = shutil.copy2(image, plugin_dir)
    inspect = moved / "bin" / inspect.name
    report = json.loads(run([inspect, "--json", copied_image], directory=scratch, environment=environment))
    assert set(report) == {"module_id", "classes"} and uuid.UUID(report["module_id"]).version == 4
    (entry,) = report["classes"]
    assert uuid.UUID(entry["cid"]).version == 4
    assert entry["contracts"] == [f"@xcom.starter/{report['module_id']}/counter;1"]

    cmake_build = project / "cmake-build"
    (project / "reader.h").unlink()
    (project / "reader-abi.h").unlink()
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
    run([idl, "generate", project, "--check"], directory=scratch, environment=environment)
    headers = [project / name for name in ("counter.h", "counter-abi.h", "reader.h", "reader-abi.h")]
    timestamps = [header.stat().st_mtime_ns for header in headers]
    run(build, directory=scratch, environment=environment)
    assert [header.stat().st_mtime_ns for header in headers] == timestamps
    run(["ctest", "--test-dir", cmake_build, "-C", "Release", "--output-on-failure"],
        directory=scratch, environment=environment)
    cmake_host = next(path for path in cmake_build.rglob(f"host{extension}") if path.is_file())
    cross_build = run([cmake_host, copied_image], directory=scratch, environment=environment)
    assert "XCOM counter value: 3" in cross_build, cross_build
    cmake_image = next(path for path in cmake_build.rglob("*") if path.is_file() and
                       path.name in {"plugin.dll", "libplugin.dll", "libplugin.dylib", "libplugin.so"})
    xmake_host = image.with_name(f"host{extension}")
    reverse = run([xmake_host, cmake_image], directory=scratch, environment=environment)
    assert "XCOM counter value: 3" in reverse, reverse

    # The separately built host still expects Add in the first slot. Insert a method
    # before it and use the alternate x86-64 convention inside the implementation.
    declaration = project / "counter.xcom"
    original = declaration.read_bytes()
    implementation = project / "counter-impl.h"
    cpp = implementation.read_text(encoding="utf-8")
    alternate = """
    [[nodiscard]] std::uint32_t Read() const noexcept { return value_; }

#if defined(__x86_64__) && (defined(__clang__) || defined(__GNUC__)) && !defined(_MSC_VER)
#if defined(_WIN32)
    __attribute__((sysv_abi))
#else
    __attribute__((ms_abi))
#endif
#endif
    std::uint32_t Add("""
    implementation.write_text(
        cpp.replace("[[nodiscard]] std::uint32_t Add(", alternate), encoding="utf-8"
    )
    extended = json.loads(original)
    extended["methods"].insert(0, {"name": "Read", "returns": "u32", "params": []})
    declaration.write_text(json.dumps(extended), encoding="utf-8")
    # Each ABI fixture must be a fresh binary. Some Make implementations compare only
    # whole seconds and can otherwise reuse an object built for the preceding layout.
    rebuild_plugin = [*build, "--clean-first", "--target", "plugin"]
    run(rebuild_plugin, directory=scratch, environment=environment)
    run([idl, "generate", declaration, "--check"], directory=scratch, environment=environment)
    adapted = run([xmake_host, cmake_image], directory=scratch, environment=environment)
    assert "XCOM counter value: 3" in adapted, adapted
    implementation.write_text(cpp, encoding="utf-8")

    # Reuse the IID and change only the binary argument type in the plugin. The existing
    # host must reject activation before it calls the incompatible method.
    changed = json.loads(original)
    changed["methods"][0]["params"][0]["type"] = "u16"
    declaration.write_text(json.dumps(changed), encoding="utf-8")
    run(rebuild_plugin, directory=scratch, environment=environment)
    run([idl, "generate", declaration, "--check"], directory=scratch, environment=environment)
    mismatch = run([xmake_host, cmake_image], directory=scratch, environment=environment, expected=1)
    assert "XCOM_ABI_MISMATCH" in mismatch, mismatch
    declaration.write_bytes(original)
    run([idl, "generate", declaration], directory=scratch, environment=environment)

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
