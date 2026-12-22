"""Local LSFG pack and OpenFrame viewer builder. No console connection."""
from __future__ import annotations

import argparse
from contextlib import contextmanager
from dataclasses import dataclass
from hashlib import sha256
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tarfile
import tempfile

if __package__:
    from . import pack
else:
    import pack

ROOT = Path(__file__).resolve().parents[2]
PRIVATE = ROOT / "lsfg-private"
ARCHIVE_SHA = "b1aee484c026cdca44367803bba21fe6f53b50e602eed6c62113cda7fa3cc29d"
PREP_SHA = "9999d5c85a24653af45253f238f250396cdacb4c3bed9f5d358e7d7c30a982c3"
FLOWS = (25, 33, 50)
INVENTORY_SHA = "b777b6eab3f246d9884d4ae0492f9cffee12b4b717bb18bf1448b300cbb222e9"
HEADERS = ("ngp_private.h", "lab_ngp_input.h", "lab_ngp_output.h", "lab_ngp_tiled.h")


def run(command, **options):
    result = subprocess.run(command, **options, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, timeout=240)
    if result.returncode:
        detail = result.stdout.decode(errors="replace").strip()[-900:]
        raise ValueError(detail or f"Build failed with exit code {result.returncode}")


def valid_file(path, digest):
    return path.is_file() and sha256(path.read_bytes()).hexdigest() == digest


@dataclass(frozen=True)
class Builder:
    kit: Path
    openframe: Path
    dll: Path | None
    output: Path = PRIVATE / "build"
    archive: Path = PRIVATE / "kit.tar.xz"
    helper: Path = PRIVATE / "prep.py"

    @property
    def present(self):
        return self.openframe / "games/present"

    def prepared(self):
        return (self.kit / "tools/ngpack.py").is_file() and all(
            (self.kit / f"work/ngs/{i}.ngs").is_file() for i in range(401, 433))

    def viewer_ready(self):
        folder = self.output / "viewer"
        return valid_file(folder / HEADERS[0], INVENTORY_SHA) and all(
            (folder / name).is_file() and (folder / name).stat().st_size for name in HEADERS[1:])

    def status(self):
        prepared = self.prepared()
        compiler = not prepared and valid_file(self.archive, ARCHIVE_SHA) and (
            valid_file(self.helper, PREP_SHA) or bool(shutil.which("powershell.exe") and shutil.which("wslpath")))
        modules = all((self.kit / f"work/spv/{i}.spv").is_file() for i in range(401, 433))
        packs = []
        for flow in FLOWS:
            path = self.output / f"native-{flow}/lsfg4.ngp"
            if path.is_file():
                try:
                    info = pack.inspect_pack(path, flow)
                except ValueError:
                    continue
                info["path"] = os.path.relpath(path, ROOT)
                packs.append(info)
        return dict(kit=prepared or compiler, prepared=prepared,
                    dll=bool(self.dll and valid_file(self.dll, pack._DLL_SHA256)),
                    openframe=(modules or compiler) and all((self.present / f).is_file() for f in ("shader.sh", "ngp_inventory.py"))
                        and bool(shutil.which("glslangValidator") and shutil.which("spirv-val")),
                    viewer=self.viewer_ready(), viewer_path=os.path.relpath(self.output / "viewer", ROOT),
                    packs=packs)

    @contextmanager
    def inventory(self, recompile):
        if not recompile and self.prepared():
            yield self.kit
            return
        if not self.dll:
            raise ValueError("Provide a supported DLL or prepared kit")
        pack._verified(self.dll, pack._DLL_SHA256)
        # Work in a fresh directory. make-pack.sh overwrites its own Flow 50 file.
        with tempfile.TemporaryDirectory(dir=self.output) as temp:
            scratch = Path(temp)
            with self.archive.open("rb") as archive:
                if sha256(archive.read()).hexdigest() != ARCHIVE_SHA:
                    raise ValueError("Expected the original FGNG v2 kit archive")
                archive.seek(0)
                with tarfile.open(fileobj=archive, mode="r:xz") as files:
                    files.extractall(scratch, filter="data")
            kit = scratch / "fgng-lsfg4-kit"
            command = ["bash", "make-pack.sh", "--flow", "50"]
            if self.helper.exists():
                helper = pack._verified(self.helper, PREP_SHA)
                run([sys.executable, "-I", "-S", "-"], cwd=kit, input=helper,
                    env={**os.environ, "DLL": str(self.dll.resolve())})
            else:
                command.append(str(self.dll.resolve()))  # upstream WSL disassembler
            run(command, cwd=kit)
            pack.inspect_pack(kit / "lsfg4.ngp", 50)
            yield kit

    def build_viewer(self, kit):
        # OpenFrame needs the Flow 50 base plus 33/25 and the actual SPIR-V
        # inventory. Never replace the user's base pack or run their kit in place.
        with tempfile.TemporaryDirectory(dir=self.output) as temp:
            root = Path(temp)
            base = root / "kit"
            pack.build_pack(kit, None, base, 50)
            for name in ("tools", "work", "data"):
                (base / name).symlink_to((kit / name).resolve(), target_is_directory=True)
            viewer = root / "viewer"
            viewer.mkdir(mode=0o700)
            env = {k: v for k, v in os.environ.items() if not k.startswith("OF_SURFACE")}
            env.update(OF_NGP_KIT=str(base), OF_SURFACE14="1")
            run(["bash", self.present / "shader.sh", viewer, "--viewer"], env=env)
            for flow in (33, 25):
                pack.inspect_pack(viewer / f"flow{flow}.ngp", flow)
            pack._verified(viewer / HEADERS[0], INVENTORY_SHA)
            for name in HEADERS[1:]:
                if not (viewer / name).stat().st_size:
                    raise ValueError(f"Empty OpenFrame header {name}")
            target = self.output / "viewer"
            backup = root / "previous"
            if target.exists():
                if target.is_symlink() or any(not file.is_file() or not (viewer / file.name).is_file()
                                              for file in target.iterdir()):
                    raise ValueError("Unexpected files in the viewer directory. Preserve them before rebuilding.")
                target.rename(backup)
            try:
                viewer.rename(target)
            except OSError:
                if backup.exists():
                    backup.rename(target)
                raise

    def build(self, flows, viewer=False, recompile=False):
        if viewer and 33 not in flows:
            raise ValueError("OpenFrame viewer requires Flow 33")
        self.output.mkdir(mode=0o700, parents=True, exist_ok=True)
        with self.inventory(recompile) as kit:
            for flow in flows:
                pack.build_pack(kit, self.dll, self.output / f"native-{flow}", flow)
            if viewer:
                self.build_viewer(kit)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", choices=("build", "status", "serve"))
    parser.add_argument("--flow", type=int, choices=FLOWS, default=33)
    parser.add_argument("--all", action="store_true", help="build all three native profiles")
    parser.add_argument("--viewer", action="store_true", help="also generate Vulkan headers")
    parser.add_argument("--recompile", action="store_true", help="start from the original archive and DLL")
    parser.add_argument("--dll", type=Path)
    parser.add_argument("--kit", type=Path, default=os.getenv("OF_NGP_KIT", PRIVATE / "fgng-lsfg4-kit"))
    parser.add_argument("--archive", type=Path, default=PRIVATE / "kit.tar.xz")
    parser.add_argument("--openframe", type=Path, default=os.getenv("OPENFRAME", PRIVATE / "OpenFramePS5"))
    parser.add_argument("--port", type=int, default=6170)
    args = parser.parse_args()
    dll = args.dll
    if dll and not valid_file(dll, pack._DLL_SHA256):
        parser.error("Expected the supported Lossless.dll (3.3.0.0)")
    if not dll:
        attached = list((ROOT / ".codex-attachments").glob("*/*/Lossless.dll"))
        if len(attached) == 1 and valid_file(attached[0], pack._DLL_SHA256):
            dll = attached[0]
    builder = Builder(args.kit.resolve(), args.openframe.resolve(), dll, archive=args.archive)
    try:
        if args.command == "serve":
            if __package__:
                from .server import serve
            else:
                from server import serve
            serve(builder, args.port)
            return
        if args.command == "build":
            builder.build(FLOWS if args.all else (args.flow,), args.viewer, args.recompile)
        print(json.dumps(builder.status(), indent=2))
    except (ValueError, OSError, tarfile.TarError, subprocess.TimeoutExpired) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
