from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile
import hashlib
import struct

root = Path(r"D:\Mizuho\Mizugi-Plugins\ExportFBXNative")
out = root.parent / "dist" / "ExportFBXNative_v2.7.zip"
files = [
    "ExportFBXNative.cpp", "ExportFBXNative.dll", "README.txt",
    "build_x64_release.bat", "validate_fbx.py",
]

dll = (root / "ExportFBXNative.dll").read_bytes()
if dll[:2] != b"MZ":
    raise RuntimeError("ExportFBXNative.dll is not a PE image")
pe_offset = struct.unpack_from("<I", dll, 0x3C)[0]
if dll[pe_offset:pe_offset + 4] != b"PE\0\0":
    raise RuntimeError("ExportFBXNative.dll has no PE signature")
machine = struct.unpack_from("<H", dll, pe_offset + 4)[0]
if machine != 0x8664:
    raise RuntimeError(f"ExportFBXNative.dll is not x64: machine=0x{machine:04X}")
if b"v2.7" not in dll:
    raise RuntimeError("ExportFBXNative.dll does not contain version v2.7")

source = (root / "ExportFBXNative.cpp").read_text(encoding="utf-8")
required = [
    "v2.7",
    "doc->GetGlobalMatrix(sceneObj,global)",
    "doc->GetGlobalInverseMatrix(sceneObj,globalInverse)",
    "obj->GetVertex(i)*globalInverse",
    "normalToLocal=global.GetTranspose3()",
    "normalToLocal.Mult3(normals.Get(fi,originalCorner))",
]
for token in required:
    if token not in source:
        raise RuntimeError(f"Export source lacks required transform mapping: {token}")

out.parent.mkdir(parents=True, exist_ok=True)
with ZipFile(out, "w", ZIP_DEFLATED) as archive:
    for relative in files:
        path = root / relative
        if not path.is_file():
            raise FileNotFoundError(path)
        archive.write(path, "ExportFBXNative/" + relative)
with ZipFile(out) as archive:
    bad = archive.testzip()
    if bad:
        raise RuntimeError(f"ZIP CRC failed: {bad}")
    if archive.read("ExportFBXNative/ExportFBXNative.dll") != dll:
        raise RuntimeError("Packaged DLL differs from the verified build")
    if archive.read("ExportFBXNative/ExportFBXNative.cpp").decode("utf-8") != source:
        raise RuntimeError("Packaged source differs from the verified source")

print(f"PACKAGE={out}")
print(f"SIZE={out.stat().st_size}")
print(f"DLL_SIZE={len(dll)}")
print(f"DLL_SHA256={hashlib.sha256(dll).hexdigest().upper()}")
print(f"SHA256={hashlib.sha256(out.read_bytes()).hexdigest().upper()}")
print("ENTRIES=" + ",".join(files))
