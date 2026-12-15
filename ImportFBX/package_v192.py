from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile
import hashlib

root = Path(r"D:\Mizuho\Mizugi-Plugins\ImportFBX")
out = root.parent / "dist" / "ImportFBX_v1.9.2.zip"
files = [
    "build.bat", "ImportFBX.cpp", "ImportFBX.dll", "README.txt", "ufbx.c", "ufbx.h",
    "tests/build_and_run.bat", "tests/import_transform_regression.cpp", "tests/mock/MQBasePlugin.h",
]
with ZipFile(out, "w", ZIP_DEFLATED) as archive:
    for relative in files:
        source = root / relative
        if not source.is_file():
            raise FileNotFoundError(source)
        archive.write(source, "ImportFBX/" + relative.replace("\\", "/"))
with ZipFile(out) as archive:
    bad = archive.testzip()
    if bad:
        raise RuntimeError(f"ZIP CRC failed: {bad}")
    if archive.read("ImportFBX/ImportFBX.dll") != (root / "ImportFBX.dll").read_bytes():
        raise RuntimeError("Packaged DLL differs from the verified build")
    source = archive.read("ImportFBX/ImportFBX.cpp").decode("utf-8")
    if "geometry_to_node" not in source or "node_to_parent" not in source or "v1.9.2" not in source:
        raise RuntimeError("Packaged source does not contain the local-TRS fix")
print(f"PACKAGE={out}")
print(f"SIZE={out.stat().st_size}")
print(f"SHA256={hashlib.sha256(out.read_bytes()).hexdigest().upper()}")
print("ENTRIES=" + ",".join(files))
