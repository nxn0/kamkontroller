import os
import pathlib
import re
import subprocess
import sys
import tempfile
import unittest


class ApplicationE2ETest(unittest.TestCase):
    expected_platform = None

    @classmethod
    def setUpClass(cls):
        cls.app = pathlib.Path(os.environ["KAM_E2E_APP"])
        if not cls.app.is_file():
            raise RuntimeError(f"Application executable does not exist: {cls.app}")
        if cls.expected_platform == "windows":
            cls.actual_platform = "windows" if sys.platform == "win32" else sys.platform
        elif cls.expected_platform == "macos":
            cls.actual_platform = "macos" if sys.platform == "darwin" else sys.platform
        else:
            cls.actual_platform = sys.platform
        if cls.actual_platform != cls.expected_platform:
            raise RuntimeError(
                f"Selected {cls.expected_platform} suite on {cls.actual_platform}"
            )

    def setUp(self):
        self.temp_dir = tempfile.TemporaryDirectory(prefix="kamkontroller-e2e-")
        self.addCleanup(self.temp_dir.cleanup)
        self.root = pathlib.Path(self.temp_dir.name)
        self.env = os.environ.copy()
        self.env["QT_QPA_PLATFORM"] = "offscreen"
        self.env["HOME"] = str(self.root)
        self.env["USERPROFILE"] = str(self.root)
        self.env["XDG_CONFIG_HOME"] = str(self.root / "config")
        self.env["APPDATA"] = str(self.root / "AppData" / "Roaming")
        self.env["LOCALAPPDATA"] = str(self.root / "AppData" / "Local")

    def run_app(self, *args, timeout=30):
        return subprocess.run(
            [str(self.app), *map(str, args)],
            env=self.env,
            capture_output=True,
            text=True,
            errors="replace",
            timeout=timeout,
            check=False,
        )

    def assert_success(self, result):
        self.assertEqual(
            result.returncode,
            0,
            msg=f"Application exited {result.returncode}\nstdout:\n{result.stdout}\nstderr:\n{result.stderr}",
        )

    def assert_png(self, path):
        path = pathlib.Path(path)
        self.assertTrue(path.is_file(), f"Screenshot was not created: {path}")
        content = path.read_bytes()
        self.assertGreater(len(content), 1000, "Screenshot is unexpectedly small")
        self.assertEqual(content[:8], b"\x89PNG\r\n\x1a\n", "Screenshot is not a PNG")
        self.assertEqual(content[12:16], b"IHDR", "Screenshot has no PNG image header")
        width = int.from_bytes(content[16:20], "big")
        height = int.from_bytes(content[20:24], "big")
        self.assertGreater(width, 0)
        self.assertGreater(height, 0)

    def test_help_and_version(self):
        help_result = self.run_app("--help")
        self.assert_success(help_result)
        self.assertIn("--screenshot", help_result.stdout)
        self.assertIn("--auto", help_result.stdout)
        self.assertIn("--test-camera", help_result.stdout)

        version_result = self.run_app("--version")
        self.assert_success(version_result)
        self.assertIn("2.0", version_result.stdout)

    def test_main_window_launch_and_screenshot(self):
        screenshot = self.root / "main-window.png"
        result = self.run_app(
            "--verbose", "--screenshot", screenshot, "--screenshot-delay", "1200"
        )
        self.assert_success(result)
        self.assert_png(screenshot)
        self.assertIn("starting", result.stderr.lower())

    def test_controls_and_debug_windows(self):
        screenshot = self.root / "tools-window.png"
        result = self.run_app(
            "--verbose",
            "--controls",
            "--debug",
            "--screenshot",
            screenshot,
            "--screenshot-delay",
            "1200",
        )
        self.assert_success(result)
        self.assert_png(screenshot)
        self.assert_png(self.root / "tools-window-debugWindow.png")

    @staticmethod
    def read_mkv_default_duration_ns(data):
        def read_vint(buf, pos, keep_marker):
            if pos >= len(buf) or buf[pos] == 0:
                return None, pos
            first = buf[pos]
            length = 1
            mask = 0x80
            while length <= 8 and (first & mask) == 0:
                mask >>= 1
                length += 1
            if length > 8 or pos + length > len(buf):
                return None, pos
            val = first if keep_marker else (first & (mask - 1))
            for i in range(1, length):
                val = (val << 8) | buf[pos + i]
            return val, pos + length

        def walk(start, end):
            pos = start
            while pos < end:
                elem_id, pos = read_vint(data, pos, keep_marker=True)
                size, pos = read_vint(data, pos, keep_marker=False)
                if elem_id is None or size is None:
                    return None
                payload_end = min(end, pos + size)
                if elem_id in (0x18538067, 0x1654AE6B, 0xAE):  # Segment, Tracks, TrackEntry
                    found = walk(pos, payload_end)
                    if found is not None:
                        return found
                elif elem_id == 0x23E383:  # DefaultDuration
                    return int.from_bytes(data[pos:payload_end], "big")
                pos = payload_end
            return None

        return walk(0, len(data))

    def assert_auto_flow(self, mode, seconds="1", expected_timelapse_fps=24):
        screenshot = self.root / f"{mode}-capture.png"
        result = self.run_app(
            "--verbose",
            "--test-camera",
            "--auto",
            f"{mode}:{seconds}",
            "--screenshot",
            screenshot,
            "--screenshot-delay",
            "2000",
            timeout=20,
        )
        self.assert_success(result)
        self.assert_png(screenshot)
        self.assertIn(f"--auto: started {mode}", result.stderr)
        if mode == "photo":
            output_dir = self.root / "kamkontroller" / "pictures"
            outputs = list(output_dir.glob("kamkontroller_*.jpg"))
            self.assertEqual(len(outputs), 1, f"Expected one photo in {output_dir}")
            self.assertGreater(outputs[0].stat().st_size, 1000)
            self.assertEqual(outputs[0].read_bytes()[:2], b"\xff\xd8", "Photo is not a JPEG")
            self.assertEqual(outputs[0].read_bytes()[-2:], b"\xff\xd9", "JPEG is incomplete")
            photo_log = re.search(r"photo saved: .* \((\d+) bytes\)", result.stderr)
            self.assertIsNotNone(photo_log, "The application did not report a successful photo save")
            self.assertGreater(int(photo_log.group(1)), 1000)
        else:
            self.assertIn("--auto: stop clicked", result.stderr)
            category = "videos" if mode == "video" else "timelapse"
            output_dir = self.root / "kamkontroller" / category
            outputs = list(output_dir.glob("kamkontroller_*.mkv"))
            self.assertEqual(len(outputs), 1, f"Expected one recording in {output_dir}")
            content = outputs[0].read_bytes()
            self.assertGreater(len(content), 1000)
            self.assertEqual(content[:4], b"\x1aE\xdf\xa3", "Recording is not a Matroska file")
            recording_log = re.search(r"Saved kamkontroller_[^\s]+\s+\((\d+) frames,", result.stderr)
            self.assertIsNotNone(recording_log, "The application did not report a successful recording")
            self.assertGreater(int(recording_log.group(1)), 0, "The recording contains no frames")
            if mode == "timelapse":
                self.assertIn(f"played back at {expected_timelapse_fps} fps", result.stderr)
                default_dur_ns = self.read_mkv_default_duration_ns(content)
                self.assertEqual(default_dur_ns, round(1_000_000_000 / expected_timelapse_fps))

    def test_photo_capture_flow(self):
        self.assert_auto_flow("photo")

    def test_video_recording_flow(self):
        self.assert_auto_flow("video")

    def test_timelapse_capture_flow(self):
        self.assert_auto_flow("timelapse")
