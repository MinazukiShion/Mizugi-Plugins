from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile
import hashlib
import struct

root = Path(r"D:\Mizuho\Mizugi-Plugins\ImportFBX")
out = root.parent / "dist" / "ImportFBX_v1.9.3.zip"
files = [
    "build.bat", "ImportFBX.cpp", "ImportFBX.dll", "README.txt", "ufbx.c", "ufbx.h",
    "tests/build_and_run.bat", "tests/import_transform_regression.cpp", "tests/mock/MQBasePlugin.h",
]

# Reject a stale or wrong-architecture DLL before packaging.
dll = (root / "ImportFBX.dll").read_bytes()
if dll[:2] != b"MZ":
    raise RuntimeError("ImportFBX.dll is not a PE image")
pe_offset = struct.unpack_from("<I", dll, 0x3C)[0]
if dll[pe_offset:pe_offset + 4] != b"PE\0\0":
    raise RuntimeError("ImportFBX.dll has no PE signature")
machine = struct.unpack_from("<H", dll, pe_offset + 4)[0]
if machine != 0x8664:
    raise RuntimeError(f"ImportFBX.dll is not x64: machine=0x{machine:04X}")
if b"v1.9.3" not in dll:
    raise RuntimeError("ImportFBX.dll does not contain version v1.9.3")

source = (root / "ImportFBX.cpp").read_text(encoding="utf-8")
required_source = [
    "v1.9.3",
    "ufbx_transform_position(&node->geometry_to_world",
    "ufbx_matrix_for_normals(&node->geometry_to_world)",
    "node->node_to_parent",
    "node->node_to_world",
]
for token in required_source:
    if token not in source:
        raise RuntimeError(f"Packaged source lacks required mapping: {token}")
if "geometry_to_node" in source:
    raise RuntimeError("Packaged source still contains the obsolete geometry_to_node mapping")

test_source = (root / "tests/import_transform_regression.cpp").read_text(encoding="utf-8")
if "raw MQ vertex must directly equal geometry_to_world without an MQ matrix" not in test_source:
    raise RuntimeError("Regression test does not enforce direct world-space vertices")
if "MESH_CENTER" not in test_source:
    raise RuntimeError("Regression test does not report mesh centers")

out.parent.mkdir(parents=True, exist_ok=True)
with ZipFile(out, "w", ZIP_DEFLATED) as archive:
    for relative in files:
        source_path = root / relative
        if not source_path.is_file():
            raise FileNotFoundError(source_path)
        archive.write(source_path, "ImportFBX/" + relative.replace("\\", "/"))

with ZipFile(out) as archive:
    bad = archive.testzip()
    if bad:
        raise RuntimeError(f"ZIP CRC failed: {bad}")
    if archive.read("ImportFBX/ImportFBX.dll") != dll:
        raise RuntimeError("Packaged DLL differs from the verified build")
    if archive.read("ImportFBX/ImportFBX.cpp").decode("utf-8") != source:
        raise RuntimeError("Packaged source differs from the verified source")

print(f"PACKAGE={out}")
print(f"SIZE={out.stat().st_size}")
print(f"DLL_SIZE={len(dll)}")
print(f"DLL_SHA256={hashlib.sha256(dll).hexdigest().upper()}")
print(f"SHA256={hashlib.sha256(out.read_bytes()).hexdigest().upper()}")
print("ENTRIES=" + ",".join(files))
