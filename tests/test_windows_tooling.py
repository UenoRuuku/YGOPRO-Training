"""Regression checks for portable setup and embedded-icon packaging guards."""
from pathlib import Path
from unittest import mock
import hashlib
import io
import os
import struct
import subprocess
import sys
import tempfile
import unittest
import zipfile

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import setup_windows
import windows_icons
import prepare_windows_runtime


class WindowsToolingTests(unittest.TestCase):
    def test_runtime_preparation_keeps_original_read_only(self):
        with tempfile.TemporaryDirectory() as directory:
            base = Path(directory)
            root, source = base / "workspace", base / "original"
            for name in ("script", "fonts", "deck", "sound", "pics"):
                (source / name).mkdir(parents=True)
            for name in ("cards.cdb", "strings.conf", "fonts/textFont.ttf", "fonts/numFont.ttf", "deck/test.ydk", "sound/summon.wav", "pics/42.jpg"):
                (source / name).write_bytes(b"source-" + name.encode())
            (root / "resource").mkdir(parents=True)
            (root / "textures").mkdir()
            (root / "textures/cover.jpg").write_bytes(b"cover")
            (root / "strings.conf").write_bytes(b"strings")
            (root / "resource/system-release.conf").write_bytes(b"default")
            output = root / "bin/release/x64"
            output.mkdir(parents=True)
            (output / "system.conf").write_bytes(b"player-settings")
            before = {str(p.relative_to(source)): p.read_bytes() for p in source.rglob("*") if p.is_file()}
            with mock.patch.object(prepare_windows_runtime, "ROOT", root), mock.patch.object(sys, "argv", ["prepare", "--source", str(source)]):
                prepare_windows_runtime.main()
            after = {str(p.relative_to(source)): p.read_bytes() for p in source.rglob("*") if p.is_file()}
            self.assertEqual(before, after)
            self.assertEqual((output / "system.conf").read_bytes(), b"player-settings")
            self.assertTrue((output / "fonts/textFont.ttf").is_file())
            self.assertTrue((output / "sound/summon.wav").is_file())
            for name in ("cards.cdb", "script", "pics", "resources.conf"):
                self.assertFalse((output / name).exists(), name)

    def test_runtime_source_cannot_overlap_output(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            with mock.patch.object(prepare_windows_runtime, "ROOT", root), mock.patch.object(sys, "argv", ["prepare", "--source", str(root)]):
                with self.assertRaises(SystemExit):
                    prepare_windows_runtime.main()
            self.assertFalse((root / "bin").exists())

    def test_shipped_icon_has_all_sizes(self):
        entries = windows_icons.icon_entries(windows_icons.ICON.read_bytes())
        self.assertEqual({(header[0] or 256) for header, _ in entries}, {16, 24, 32, 48, 64, 128, 256})

    def test_invalid_icon_offsets_rejected(self):
        icon = bytearray(windows_icons.ICON.read_bytes())
        struct.pack_into("<I", icon, 18, len(icon))
        with self.assertRaises(ValueError):
            windows_icons.icon_entries(icon)

    def test_source_paths_cannot_escape(self):
        with tempfile.TemporaryDirectory() as directory:
            for name in ("../escape", "/escape", "C:/escape", "a\\escape"):
                with self.subTest(name=name), self.assertRaises(ValueError):
                    setup_windows.inside(Path(directory), name)

    def test_archive_extract_and_escape_rejection(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            package = {"name": "fixture", "target": "source", "strip_components": 1, "sha256": "fixture"}
            archive = root / "fixture.zip"
            with zipfile.ZipFile(archive, "w") as stream:
                stream.writestr("prefix/include/header.h", "locked source")
            setup_windows.unpack(package, archive, root)
            self.assertEqual((root / "source/include/header.h").read_text(), "locked source")
            with zipfile.ZipFile(archive, "w") as stream:
                stream.writestr("prefix/../../escape", "bad")
            with self.assertRaises(ValueError):
                setup_windows.unpack(package, archive, root, force=True)
            self.assertFalse((root / "escape").exists())

    def test_corrupt_download_does_not_replace_cache(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            archive = root / "fixture.zip"
            archive.write_bytes(b"existing cache")
            package = {"name": "fixture", "archive": archive.name, "sha256": hashlib.sha256(b"expected").hexdigest(), "url": "https://example.invalid/fixture.zip"}
            with mock.patch.object(setup_windows.urllib.request, "urlopen", return_value=io.BytesIO(b"corrupt")):
                with self.assertRaises(ValueError):
                    setup_windows.fetch(package, root)
            self.assertEqual(archive.read_bytes(), b"existing cache")
            self.assertFalse(archive.with_suffix(".zip.partial").exists())

    @unittest.skipUnless(os.name == "nt", "Windows resource API")
    def test_binary_matches_and_corrupt_icon_fails(self):
        executable = ROOT / "bin/release/x64/YGO-PRO-Training.exe"
        self.assertEqual(len(windows_icons.verify_icon(executable)), 7)
        with tempfile.TemporaryDirectory() as directory:
            icon = bytearray(windows_icons.ICON.read_bytes())
            start = struct.unpack_from("<I", icon, 18)[0]
            icon[start + 20] ^= 1
            incorrect = Path(directory) / "incorrect.ico"
            incorrect.write_bytes(icon)
            with self.assertRaises(ValueError):
                windows_icons.verify_icon(executable, incorrect)

    @unittest.skipUnless(os.name == "nt", "Windows packaging")
    def test_packaging_refuses_wrong_binary_before_creating_output(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            runtime = root / "runtime"
            runtime.mkdir()
            for name in ("fonts", "deck", "textures", "sound"):
                (runtime / name).mkdir()
            (runtime / "sound/test.wav").write_bytes(b"fixture")
            (runtime / "strings.conf").write_text("fixture")
            # The Python launcher is a real PE with a different icon.
            (runtime / "YGO-PRO-Training.exe").write_bytes(Path(sys.executable).read_bytes())
            output = root / "output"
            result = subprocess.run([sys.executable, str(ROOT / "tools/package_windows.py"), "--runtime", str(runtime), "--output", str(output)], capture_output=True, text=True)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("icon", result.stderr.lower())
            self.assertFalse(output.exists())


if __name__ == "__main__":
    unittest.main(verbosity=2)
