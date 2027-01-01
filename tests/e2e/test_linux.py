from common import ApplicationE2ETest


class LinuxE2ETest(ApplicationE2ETest):
    expected_platform = "linux"

    def write_settings(self, content):
        config_dir = self.root / "config" / "KamKontroller"
        config_dir.mkdir(parents=True, exist_ok=True)
        (config_dir / "KamKontroller.conf").write_text(content, encoding="utf-8")

    def test_timelapse_persisted_playback_fps(self):
        self.write_settings("[timelapse]\noutputFps=10\n")
        self.assert_auto_flow("timelapse", expected_timelapse_fps=10)

    def test_timelapse_invalid_persisted_fps_uses_default(self):
        self.write_settings("[timelapse]\noutputFps=0\n")
        self.assert_auto_flow("timelapse", expected_timelapse_fps=24)
