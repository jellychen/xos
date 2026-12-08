"""Build and try IPC with two local processes and automatically cleaned resources."""

from __future__ import annotations

from contextlib import ExitStack
import os
from pathlib import Path
import platform
import runpy
import shutil
import stat
import subprocess
import sys
from tempfile import TemporaryDirectory, TemporaryFile
import time


SCRIPT = Path(__file__).resolve()
PROJECT = SCRIPT.parents[2]
USAGE = """macOS / Linux / BSD / Solaris  python3 benchmark/ipc/try-ipc.py [文件路径 ...]
Windows 运行        py -3 benchmark/ipc/try-ipc.py [文件路径 ...]

直接运行就能体验。也可以把一个或多个本地文件拖到命令末尾再回车。"""
REJECTED = 4
DELIVERY_UNKNOWN = 5
UNSUPPORTED = 77


def stop_process(child: subprocess.Popen[str]) -> None:
    """Stop a demo process before removing its private directory."""
    if child.poll() is None:
        child.kill()
        child.wait()


def try_activation(executable: Path, scratch: Path, paths: list[str]) -> int:
    """Start the receiver, send one request and wait for dispatch."""
    with TemporaryDirectory(prefix="ipc-", dir=scratch) as directory, ExitStack() as stack:
        private_dir = Path(directory)
        name = f"org.xos.ipc.try.{os.getpid()}"
        command = [str(executable), directory, name]
        primary_log = private_dir / "receiver.log"
        with primary_log.open("wb") as log:
            primary = stack.enter_context(subprocess.Popen(
                command, stdout=log, stderr=subprocess.STDOUT,
            ))
        stack.callback(stop_process, primary)

        ready_by = time.monotonic() + 10
        while True:
            status = primary.poll()
            output = primary_log.read_text(encoding="utf-8", errors="replace")
            if status == UNSUPPORTED:
                return UNSUPPORTED
            if status is not None:
                raise RuntimeError(f"接收进程启动失败。\n{output.strip()}")
            if f"listening {name}" in output.splitlines():
                break
            if time.monotonic() >= ready_by:
                raise RuntimeError("接收进程启动超时，可以重新运行体验命令。")
            time.sleep(0.02)

        files = paths or [str(private_dir / filename)
                          for filename in ("第一份示例.txt", "第二份示例.txt")]
        secondary = stack.enter_context(subprocess.Popen(
            [*command, *files], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
            encoding="utf-8", errors="replace",
        ))
        stack.callback(stop_process, secondary)
        try:
            output, _ = secondary.communicate(timeout=10)
        except subprocess.TimeoutExpired:
            return DELIVERY_UNKNOWN
        if secondary.returncode in (REJECTED, UNSUPPORTED):
            return secondary.returncode
        if secondary.returncode == 1:
            raise RuntimeError(f"发送前遇到问题。\n{output.strip()}")
        if secondary.returncode != 0 or "accepted" not in output.splitlines():
            return DELIVERY_UNKNOWN

        try:
            status = primary.wait(timeout=3)
        except subprocess.TimeoutExpired:
            return DELIVERY_UNKNOWN
        if status != 0:
            return DELIVERY_UNKNOWN
    return 0


def run_in_clean_build(paths: list[str]) -> int:
    """Build the demo inside the isolated workspace created by run-clean.py."""
    subprocess.run(["xmake", "build", "ipc_activation_demo"], cwd=PROJECT, check=True)
    scratch = Path(os.environ["NXR_TEST_RUN_DIR"])
    name = "ipc_activation_demo.exe" if os.name == "nt" else "ipc_activation_demo"
    artifacts = [path for path in (scratch / "build").rglob(name)
                 if path.is_file()]
    if len(artifacts) != 1:
        raise RuntimeError("无法确定本次构建生成的 IPC 程序。")
    return try_activation(artifacts[0], scratch, paths)


def main(arguments: list[str]) -> int:
    """Show a short result and retain compiler diagnostics only when useful."""
    if arguments[:1] == ["--run-in-clean-build"] and "NXR_TEST_RUN_DIR" in os.environ:
        try:
            return run_in_clean_build(arguments[1:])
        except subprocess.CalledProcessError:
            return 2
        except (OSError, RuntimeError) as error:
            print(error, file=sys.stderr)
            return 3

    if arguments in (["-h"], ["--help"]):
        print(USAGE)
        return 0
    if platform.system() not in {
        "Darwin", "Linux", "Windows", "FreeBSD", "NetBSD", "OpenBSD", "DragonFly",
        "SunOS",
    }:
        print("当前系统不支持 IPC 体验（unsupported）。")
        return UNSUPPORTED

    paths = []
    for argument in (arguments[1:] if arguments[:1] == ["--"] else arguments):
        try:
            path = Path(argument).expanduser().absolute()
            if not argument or not stat.S_ISREG(path.stat().st_mode):
                print(f"请选择一个普通文件。收到的路径是 {argument!r}。", file=sys.stderr)
                return 2
        except FileNotFoundError:
            print(f"找不到文件 {argument!r}。请检查路径，或把文件拖到命令末尾。", file=sys.stderr)
            return 2
        except PermissionError:
            print(f"没有权限访问 {argument!r}。请选择当前账户可以访问的文件。", file=sys.stderr)
            return 2
        except (OSError, RuntimeError, ValueError):
            print(f"无法访问文件 {argument!r}。请检查路径和权限。", file=sys.stderr)
            return 2
        paths.append(str(path))

    if not shutil.which("xmake"):
        print("找不到 xmake。请安装 xmake，重新打开终端后再试。", file=sys.stderr)
        return 2

    print("正在构建并体验 IPC，请稍候……", flush=True)
    run_clean = runpy.run_path(str(PROJECT / "benchmark" / "run-clean.py"))["main"]
    with TemporaryFile() as log:
        status = run_clean(
            ["--ipc_only=y", "--ipc_demo_only=y", "--", sys.executable, str(SCRIPT),
             "--run-in-clean-build", *paths],
            {"PYTHONIOENCODING": "utf-8"},
            output=log,
            # Keep Unix socket paths short within the same workspace cleaned on interruption.
            temporary_parent="/tmp" if os.name == "posix" else None,
        )
        if status == 0:
            print(f"IPC 体验成功。已将 {len(paths) or 2} 个文件路径交给主实例。")
        elif status == UNSUPPORTED:
            print("当前环境不支持本机 IPC（unsupported）。")
        elif status == 130:
            print("已取消 IPC 体验。")
        elif status == REJECTED:
            print("主实例拒绝了这次交接。请检查文件路径，必要时分批传递。", file=sys.stderr)
        elif status == DELIVERY_UNKNOWN:
            print("无法确认交接结果。主实例可能已经收到，请核对后再决定是否重试。",
                  file=sys.stderr)
        else:
            if status == 3:
                print("IPC 体验未完成，请查看下面的原因。", file=sys.stderr)
            else:
                print("构建未完成。请确认已安装 xmake 和 C++20 编译器。", file=sys.stderr)
            log.seek(0)
            details = log.read().decode("utf-8", errors="replace").strip().splitlines()
            if details:
                print("\n".join(details[-12:]), file=sys.stderr)
    return status


if __name__ == "__main__":
    if os.name == "nt":
        for stream in (sys.stdout, sys.stderr):
            if not stream.isatty():
                stream.reconfigure(encoding="utf-8", errors="backslashreplace")
    try:
        sys.exit(main(sys.argv[1:]))
    except KeyboardInterrupt:
        print("\n已取消 IPC 体验。", file=sys.stderr)
        sys.exit(130)
    except OSError as error:
        print(f"无法启动 IPC 体验。{error}", file=sys.stderr)
        sys.exit(1)
