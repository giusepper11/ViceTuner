"""Local builder tests with no network, kit or Vulkan dependency."""
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

if __package__:
    from . import build, pack
else:
    import build
    import pack


class BuilderTests(unittest.TestCase):
    def setUp(self):
        directory = TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.builder = build.Builder(self.root / "kit", self.root / "of", None,
                                     self.root / "output", self.root / "archive", self.root / "prep")

    def test_empty_inventory(self):
        self.assertFalse(any(self.builder.status()[k] for k in
                             ("kit", "prepared", "dll", "openframe", "viewer", "packs")))
        with self.assertRaisesRegex(ValueError, "DLL"):
            self.builder.build((33,))
        with self.assertRaisesRegex(ValueError, "Flow 33"):
            self.builder.build((25,), viewer=True)

    def test_status_excludes_invalid_builds(self):
        native = self.builder.output / "native-25"
        native.mkdir(parents=True)
        (native / "lsfg4.ngp").write_bytes(b"invalid")
        viewer = self.builder.output / "viewer"
        viewer.mkdir()
        for name in build.HEADERS:
            (viewer / name).write_bytes(b"invalid")
        status = self.builder.status()
        self.assertEqual(status["packs"], [])
        self.assertFalse(status["viewer"])

    def test_failed_viewer_leaves_previous_result(self):
        viewer = self.builder.output / "viewer"
        viewer.mkdir(parents=True)
        header = viewer / "ngp_private.h"
        header.write_bytes(b"old")
        with patch.object(pack, "build_pack", side_effect=lambda kit, dll, dest, flow: dest.mkdir()), \
                patch.object(build, "run", side_effect=ValueError("compiler failed")):
            with self.assertRaisesRegex(ValueError, "compiler failed"):
                self.builder.build_viewer(self.builder.kit)
        self.assertEqual(header.read_bytes(), b"old")
        self.assertEqual(list(self.builder.output.iterdir()), [viewer])


if __name__ == "__main__":
    unittest.main()
