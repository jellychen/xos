"""Verify SDK inventory parsing with the command formats CMake generates."""
import json
import os
from pathlib import Path
import runpy
import shlex
import subprocess
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch


inventory = runpy.run_path(str(Path(__file__).resolve().parents[3] / "components/ui/tools/api_inventory.py"))


class CompilerCommands(unittest.TestCase):
    def test_explicit_arguments(self):
        args = ["clang++", "-I/include path", "-c", "all-headers.cc"]
        self.assertEqual(inventory["compiler_arguments"]({"arguments": args}), args)

    def test_quoted_flags(self):
        args = ["clang++", r"-IC:\SDK files\include", '-DNAME="UI SDK"', "-c", "all-headers.cc"]
        command = subprocess.list2cmdline(args) if os.name == "nt" else shlex.join(args)
        self.assertEqual(inventory["compiler_arguments"]({"command": command}), args)

    def test_msvc_has_no_clang_inventory(self):
        with TemporaryDirectory() as folder, patch("subprocess.check_output") as probe:
            root = Path(folder)
            for compiler in (r"C:\PROGRA~1\MSVC\bin\cl.exe", r"C:\Program Files\LLVM\bin\clang-cl.exe"):
                command = subprocess.list2cmdline([compiler, "/c", "all-headers.cc"])
                if os.name != "nt":
                    command = "cl /c all-headers.cc"
                db = [{"file": "all-headers.cc", "command": command}]
                (root / "compile_commands.json").write_text(json.dumps(db), encoding="utf-8")
                self.assertIsNone(inventory["check_declarations"](root, root))
            probe.assert_not_called()
