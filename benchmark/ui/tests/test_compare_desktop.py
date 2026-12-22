"""Check that a faster draw cannot conceal a slower native resize."""
import contextlib
import io
import json
from pathlib import Path
import runpy
from subprocess import CompletedProcess
import sys
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch


compare = runpy.run_path(str(Path(__file__).with_name("compare-desktop.py")))["main"]


class DesktopComparison(unittest.TestCase):
    def check(self, candidate_ms, *args, gpu=None):
        def run(command, **kwargs):
            candidate = Path(command[0]).parent.name == "candidate"
            latency = candidate_ms if candidate else 10
            output = (f"Paced 900, 60.0 Hz, draw + submit p95 {2 if candidate else 3} ms, max 5 ms, "
                      "interval p95 17 ms, max 34 ms, 180 confirmed resizes, 64 views, RSS delta -1 MiB\n"
                      "Intervals longer than 1.75 refresh periods 1 / 899\n")
            if gpu and command[2] == "gpu":
                peak, idle = gpu if candidate else (1000, 500)
                output += 'SOAK ' + json.dumps(dict(gpu_local_bytes=peak)) + "\n"
                output += 'SOAK_END ' + json.dumps(dict(gpu_local_bytes=idle)) + "\n"
            if latency == "failed":
                return CompletedProcess(command, 1, b"FAIL open_resources")
            if latency is not None:
                output += f"Resize to matching submission p95 {latency} ms, max 35 ms\n"
            else:
                output = output.replace("confirmed resizes", "resize requests")
            return CompletedProcess(command, 0, output.encode())

        with TemporaryDirectory() as directory:
            report = Path(directory) / "comparison.json"
            argv = ["compare-desktop.py", "reference", "candidate", "--report", str(report), *args]
            with patch.object(sys, "argv", argv), patch("platform.platform", return_value="test"), patch("subprocess.run", run), \
                    contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
                status = compare()
            data = json.loads(report.read_text(encoding="utf-8"))
            self.assertEqual(status == 0, data["passed"])
            return data

    def test_resize_regression(self):
        data = self.check(12, "--max-work-regression-percent", "0", "--max-resize-regression-percent", "10")
        self.assertFalse(data["passed"])
        for result in data["renderers"].values():
            self.assertEqual(result["median_resize_p95_ms"], {"reference": 10, "candidate": 12})
            self.assertEqual(result["candidate"][0]["long_intervals"], 1)

    def test_inclusive_threshold(self):
        self.assertTrue(self.check(11, "--max-resize-regression-percent", "10")["passed"])

    def test_failure_before_timing_summary(self):
        result = self.check("failed")
        self.assertFalse(result["passed"])
        for samples in result["renderers"].values():
            self.assertEqual(len(samples["candidate"]), 3)
            self.assertEqual(samples["candidate"][0]["output"], "FAIL open_resources")
            self.assertNotIn("median_work_p95_ms", samples)

    def test_gpu_memory_limits(self):
        flags = ("--max-gpu-memory-regression-percent", "10")
        result = self.check(10, *flags, gpu=(1100, 550))
        self.assertTrue(result["passed"])
        self.assertEqual(result["renderers"]["gpu"]["median_gpu_local_peak_bytes"]["candidate"], 1100)
        self.assertNotIn("median_gpu_local_idle_bytes", result["renderers"]["cpu"])
        self.assertFalse(self.check(10, *flags, gpu=(1101, 500))["passed"])
        self.assertFalse(self.check(10, *flags, gpu=(1000, 551))["passed"])
        self.assertFalse(self.check(10, *flags, gpu=(-1, -1))["passed"])
        self.assertFalse(self.check(10, *flags)["passed"])

    def test_legacy_output(self):
        self.assertTrue(self.check(None)["passed"])
        self.assertFalse(self.check(None, "--max-resize-regression-percent", "0")["passed"])


if __name__ == "__main__":
    unittest.main()
