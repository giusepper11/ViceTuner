"""Build private 4K LSFG 4 packs from a prepared FGNG v2 kit."""

from __future__ import annotations

import hashlib
import subprocess
import sys
import tempfile
from pathlib import Path


# Pinned independently of the user's kit. The pack digest covers the entire
# graph, including the 32 compiled shaders and the NGP1 header.
_DLL_SHA256 = "91bf76c28891de37b93ebf34c21b4f195da518a0a6f69e9f5dd642e04bb0d540"
_WRITER_SHA256 = "a11cc733ab0063c995c81b5a134b845dfc97fbfdf031b4e97ab4c60d07af460e"
_GRAPH_SHA256 = {
    25: "c88344c96700dc1b546266ac2a248d21d23ec3fd55b84fa4bea6d48385ebbd4f",
    33: "6295f16cb85109c80cd5265646041b47d383a7ebdebcc095fdf5e9fb1df32976",
    50: "b9d8fb45bc7b79fe2e4089716be265d90a4ceb229d084ca25aac50e60b6ec77b",
}
_PACK_SHA256 = {
    25: "fc3bd9491dc22151fab0c4b1190567c445bd346669edc6ae3c355e52aee9f70a",
    33: "2208c528f2a3ac5ab8f57bf0b6d609a645f12ddcd3d458560a2a098ea694603d",
    50: "7c1cb46ecbb12c69514cc63f604bc85f57874dc9d04cfa45336556fa05df9a80",
}


def _check_flow(flow: int) -> None:
    if not isinstance(flow, int) or flow not in _PACK_SHA256:
        raise ValueError("LSFG flow must be 25, 33 or 50")


def _verified(path: Path, expected: str) -> bytes:
    data = path.read_bytes()
    if hashlib.sha256(data).hexdigest() != expected:
        raise ValueError(f"Unexpected SHA-256 for {path.name} (expected {expected})")
    return data


def inspect_pack(path: Path, flow: int) -> dict:
    """Require an exact known 3840x2160 NGP1 pack for the requested flow."""
    _check_flow(flow)
    digest = _PACK_SHA256[flow]
    data = _verified(path, digest)
    return {"bytes": len(data), "sha256": digest, "flow": flow, "path": str(path)}


def build_pack(kit: Path, dll: Path | None, dest: Path, flow: int) -> Path:
    """Repack work/ngs and publish atomically. An optional DLL is checked only."""
    _check_flow(flow)
    if dll is not None:
        _verified(dll, _DLL_SHA256)
    writer = _verified(kit / "tools/ngpack.py", _WRITER_SHA256)
    graph = _verified(kit / f"data/pack_3840x2160_f{flow}.txt", _GRAPH_SHA256[flow])
    shaders = kit / "work/ngs"
    if not shaders.is_dir():
        raise ValueError(f"Prepare the FGNG kit first: missing {shaders}")

    dest.mkdir(parents=True, exist_ok=True, mode=0o700)
    target = dest / "lsfg4.ngp"
    with tempfile.TemporaryDirectory(dir=dest) as temp:
        staged = Path(temp) / target.name
        graph_path = Path(temp) / "graph.txt"
        graph_path.write_bytes(graph)
        # Execute only the verified writer bytes, with isolated Python imports.
        result = subprocess.run(
            [sys.executable, "-I", "-S", "-", graph_path, shaders, staged],
            input=writer, capture_output=True,
        )
        if result.returncode:
            raise ValueError(f"NGP packing failed: {result.stderr.decode(errors='replace').strip()}")
        inspect_pack(staged, flow)
        staged.chmod(0o600)
        staged.replace(target)
    return target
