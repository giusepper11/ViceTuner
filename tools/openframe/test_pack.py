"""Run with python3 -B -m unittest tools.openframe.test_pack."""

import hashlib
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

if __package__:
    from . import pack
else:
    import pack


KIT = Path(__file__).resolve().parents[2] / "lsfg-private/fgng-lsfg4-kit"


class PackTests(unittest.TestCase):
    def setUp(self):
        private = tempfile.TemporaryDirectory()
        self.addCleanup(private.cleanup)
        self.root = Path(private.name)
        self.dest = self.root / "output directory"

    def test_invalid_flow(self):
        for flow in (0, 30, 33.0, "33"):
            with self.subTest(flow=flow), self.assertRaises(ValueError):
                pack.build_pack(self.root, None, self.dest, flow)
        self.assertFalse(self.dest.exists())

    def test_unrecognized_dll_and_writer(self):
        dll = self.root / "Lossless.dll"
        dll.write_bytes(b"unknown")
        with self.assertRaisesRegex(ValueError, "Lossless.dll"):
            pack.build_pack(self.root, dll, self.dest, 33)
        (self.root / "tools").mkdir()
        (self.root / "tools/ngpack.py").write_bytes(b"unknown")
        with self.assertRaisesRegex(ValueError, "ngpack.py"):
            pack.build_pack(self.root, None, self.dest, 33)
        self.assertFalse(self.dest.exists())

    def test_publish_only_verified_bytes(self):
        # A self-contained fixture keeps the atomicity test usable in public CI.
        writer = b"import sys, shutil; shutil.copyfile(sys.argv[1], sys.argv[3])"
        graph = b"synthetic data"
        for folder in ("work/ngs", "tools", "data"):
            (self.root / folder).mkdir(parents=True)
        (self.root / "tools/ngpack.py").write_bytes(writer)
        (self.root / "data/pack_3840x2160_f33.txt").write_bytes(graph)
        self.dest.mkdir()
        target = self.dest / "lsfg4.ngp"
        target.write_bytes(b"old")
        with patch.object(pack, "_WRITER_SHA256", hashlib.sha256(writer).hexdigest()), \
                patch.dict(pack._GRAPH_SHA256, {33: hashlib.sha256(graph).hexdigest()}):
            with self.assertRaisesRegex(ValueError, "lsfg4.ngp"):
                pack.build_pack(self.root, None, self.dest, 33)
            self.assertEqual(target.read_bytes(), b"old")
            self.assertEqual(list(self.dest.iterdir()), [target])
            with patch.dict(pack._PACK_SHA256, {33: hashlib.sha256(graph).hexdigest()}):
                self.assertEqual(pack.build_pack(self.root, None, self.dest, 33), target)
            self.assertEqual(target.read_bytes(), graph)
            self.assertEqual(target.stat().st_mode & 0o777, 0o600)

    @unittest.skipUnless((KIT / "work/ngs").is_dir(), "requires local prepared FGNG kit")
    def test_private_pack_profiles(self):
        for flow, size in ((25, 429580), (33, 429580), (50, 434172)):
            with self.subTest(flow=flow):
                path = pack.build_pack(KIT, None, self.dest, flow)
                info = pack.inspect_pack(path, flow)
                self.assertEqual(info["bytes"], size)
                self.assertEqual(info["sha256"], hashlib.sha256(path.read_bytes()).hexdigest())
                self.assertEqual(info["path"], str(path))
                self.assertEqual(info["flow"], flow)
                with self.assertRaises(ValueError):
                    pack.inspect_pack(path, 33 if flow != 33 else 25)


if __name__ == "__main__":
    unittest.main()
