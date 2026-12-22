"""Check that a broken native test cannot pass the desktop endurance gate."""
import contextlib
import io
import json
import os
from pathlib import Path
import runpy
import sys
from tempfile import TemporaryDirectory
import unittest


run_endurance = runpy.run_path(str(Path(__file__).with_name("release-check.py")))["run_endurance"]
SAMPLE = "SOAK " + json.dumps(dict(elapsed_ms=200, paced=12, rss_bytes=1234,
                                   open_resources=4, resizes=1, resize_max_us=2500, long_intervals=0))
END = "SOAK_END " + json.dumps(dict(elapsed_ms=1000, paced=60, resizes=10,
                                    resize_max_us=3100, long_intervals=0))
FINISH = "PASS native idle, animation, resize and memory checks"


class EnduranceMonitor(unittest.TestCase):
    def verify(self, source, reason=None, silence=3, args=()):
        with TemporaryDirectory() as work, contextlib.redirect_stdout(io.StringIO()):
            results = []
            ok = run_endurance(results, "fixture", [sys.executable, "-u", "-c", source, *args],
                               work, os.environ, 1, Path(work) / "test.json", silence)
            result, = results
            self.assertEqual(ok, reason is None, result)
            if reason:
                self.assertIn(reason, result["reason"])
            return result, Path(result["log"]).read_text(encoding="utf-8")

    def test_no_progress(self):
        # An active process and increasing resize count are insufficient.
        stalled = SAMPLE.replace('"elapsed_ms": 200', '"elapsed_ms": 400').replace(
            '"resizes": 1', '"resizes": 2')
        self.verify(f"print({SAMPLE!r}); print({stalled!r})", "stopped advancing")

    def test_blocked_pump(self):
        result, log = self.verify(f"import time; print({SAMPLE!r}); time.sleep(10)", "heartbeat", 1)
        self.assertEqual(result["samples"], 1)
        self.assertIn(SAMPLE, log)
        self.assertNotEqual(result["exit_code"], 0)

    def test_missing_or_invalid_samples(self):
        self.verify("print('SOAK {}')", "Invalid endurance sample")
        self.verify(f"print({FINISH!r})", "ended early")

    def test_frozen_resizes(self):
        frozen = SAMPLE.replace('"elapsed_ms": 200', '"elapsed_ms": 4000').replace('"paced": 12', '"paced": 240')
        self.verify(f"print({SAMPLE!r}); print({frozen!r})", "Confirmed resizes stopped")

    def test_truncated_or_reversed(self):
        self.verify(f"print({SAMPLE!r}); print({FINISH!r})", "ended early")
        reversed_peak = END.replace("3100", "2000")
        self.verify(f"print({SAMPLE!r}); print({reversed_peak!r})", "moved backwards")

    def test_sustained_target(self):
        slow = SAMPLE.replace('"elapsed_ms": 200', '"elapsed_ms": 10000').replace('"paced": 12', '"paced": 1100')
        result, _ = self.verify(f"print({slow!r})", "110.00 paced frames/s", args=("--target-hz", "120"))
        self.assertEqual(result["min_interval_fps"], 110)

    def test_gpu_usage_peak_and_idle(self):
        first = json.loads(SAMPLE.removeprefix("SOAK "))
        first["gpu_local_bytes"] = 4096
        peak = dict(first, elapsed_ms=650, paced=39, resizes=6, gpu_local_bytes=8192)
        end = json.loads(END.removeprefix("SOAK_END "))
        end["gpu_local_bytes"] = 3072
        result, _ = self.verify(
            f"import time; print('SOAK', {json.dumps(first)!r}); print('SOAK', {json.dumps(peak)!r}); "
            f"time.sleep(1); print('SOAK_END', {json.dumps(end)!r}); print({FINISH!r})"
        )
        self.assertEqual(result["gpu_local_bytes"],
                         dict(first=4096, peak=8192, idle=3072, delta=-1024, samples=3))

    def test_gpu_sample_invalid_or_lost(self):
        for invalid in (-2, False, 1.5):
            with self.subTest(value=invalid):
                bad = SAMPLE[:-1] + ', "gpu_local_bytes": ' + json.dumps(invalid) + "}"
                self.verify(f"print({bad!r})", "Invalid Local GPU memory sample")
        first = SAMPLE[:-1] + ', "gpu_local_bytes": 2048}'
        lost = END[:-1] + ', "gpu_local_bytes": -1}'
        self.verify(f"print({first!r}); print({lost!r})", "Local GPU memory samples stopped")

    def test_handle_summary(self):
        first = SAMPLE[:-1] + ', "gdi_objects": 0, "user_objects": 9}'
        end = END[:-1] + ', "open_resources": 6, "gdi_objects": 1, "user_objects": 7}'
        result, _ = self.verify(
            f"import time; print({first!r}); time.sleep(1); print({end!r}); print({FINISH!r})"
        )
        self.assertEqual(result["open_resources"]["delta"], 2)
        self.assertEqual(result["gdi_objects"]["idle"], 1)
        self.assertEqual(result["user_objects"]["delta"], -2)

    def test_completed(self):
        result, log = self.verify(f"import time; print({SAMPLE!r}); time.sleep(1); print({END!r}); print({FINISH!r})")
        self.assertEqual(result["samples"], 1)
        self.assertIn(FINISH, log)
        self.assertEqual(result["measurement"]["resizes"], 10)
        self.assertNotIn("gpu_local_bytes", result)


if __name__ == "__main__":
    unittest.main()
