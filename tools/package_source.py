"""Package the source tree without logs, credentials or build intermediates."""
from pathlib import Path
import argparse
import hashlib
import json
import zipfile

from package_zygisk import ROOT, module_properties

IGNORED_DIRS = {".git", ".gradle", ".idea", ".cxx", "build", "artifacts", "dist",
                "__pycache__", "obj", "out", "bin", "node_modules"}
IGNORED_FILES = {".DS_Store", "local.properties"}
IGNORED_SUFFIXES = {".pyc", ".pyo", ".log"}


def iter_sources():
    for path in sorted(ROOT.rglob("*")):
        relative = path.relative_to(ROOT)
        if any(part in IGNORED_DIRS for part in relative.parts):
            continue
        if not path.is_file() or path.name in IGNORED_FILES or path.suffix in IGNORED_SUFFIXES:
            continue
        yield relative.as_posix(), path


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--module", type=Path)
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    version = module_properties()["version"]
    module = args.module or ROOT / "dist" / f"LibTool-Classic-MultiEngine-{version}.zip"
    destination = args.output or module.with_name(f"{module.stem}-source.zip")
    prefix = f"LibTool-Classic-MultiEngine-{version}/"
    files = {prefix + relative: path.read_bytes() for relative, path in iter_sources()}
    with zipfile.ZipFile(module) as archive:
        if archive.testzip():
            raise ValueError("Module CRC failure")
        payload = archive.read("payload/arm64-v8a.so")
        artifact = ROOT / "artifacts/arm64-v8a/libTool.so"
        if artifact.is_file() and payload != artifact.read_bytes():
            raise ValueError("Module and artifacts payload differ (arm64-v8a)")
        if archive.read("CHANGELOG.md") != files[prefix + "module/CHANGELOG.md"]:
            raise ValueError("Module and source repair histories differ")
    destination.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(destination, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as archive:
        for name, data in sorted(files.items()):
            info = zipfile.ZipInfo(name, (2026, 11, 15, 0, 0, 0))
            info.create_system = 3
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = (0o100755 if name.endswith(".sh") or name.endswith("update-binary")
                                  else 0o100644) << 16
            archive.writestr(info, data)
    with zipfile.ZipFile(destination) as archive:
        if archive.testzip():
            raise ValueError("Source CRC failure")
        if set(archive.namelist()) != set(files):
            raise ValueError("Source file coverage differs")
        for name, data in files.items():
            if archive.read(name) != data:
                raise ValueError(f"Source readback mismatch: {name}")
    checksum = hashlib.sha256(destination.read_bytes()).hexdigest()
    destination.with_suffix(".zip.sha256").write_bytes((checksum + "  " + destination.name + "\n").encode())
    print(json.dumps({"source_zip": str(destination), "files": len(files), "bytes": destination.stat().st_size,
                      "sha256": checksum, "crc": "pass", "source_readback": "pass",
                      "module_payload_match": "checked" if (ROOT / "artifacts/arm64-v8a/libTool.so").is_file() else "no-artifact",
                      }, indent=2))


if __name__ == "__main__":
    main()
