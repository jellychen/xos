"""Check cleanup of the offline WebView2 fixture after its native host exits."""
from pathlib import Path
import runpy
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch


release_profile = runpy.run_path(str(Path(__file__).with_name("webview-release.py")))["release_profile"]


def locked_file():
    error = PermissionError("WebView2 metrics file still open")
    error.winerror = 32
    return error


class ProfileCleanup(unittest.TestCase):
    def test_missing_profile(self):
        with TemporaryDirectory() as work:
            release_profile(Path(work))

    def test_transient_lock(self):
        with TemporaryDirectory() as work:
            with patch("shutil.rmtree", side_effect=[locked_file(), None]) as remove, \
                    patch("time.sleep") as pause:
                release_profile(Path(work))
                self.assertEqual(remove.call_count, 2)
                remove.assert_called_with(Path(work) / "profile")
                pause.assert_called_once()

    def test_persistent_lock(self):
        with TemporaryDirectory() as work:
            with patch("shutil.rmtree", side_effect=locked_file()), \
                    patch("time.monotonic", side_effect=[10, 31]):
                with self.assertRaises(PermissionError):
                    release_profile(Path(work))

    def test_other_failure(self):
        with TemporaryDirectory() as work:
            with patch("shutil.rmtree", side_effect=OSError("device failure")), \
                    patch("time.sleep") as pause:
                with self.assertRaisesRegex(OSError, "device failure"):
                    release_profile(Path(work))
                pause.assert_not_called()


if __name__ == "__main__":
    unittest.main()
